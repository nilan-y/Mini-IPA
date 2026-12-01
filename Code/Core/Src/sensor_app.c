#include "sensor_app.h"
#include "main.h"
#include "custom_bus.h"
#include "vl53l4cd_api.h"
#include "usbd_cdc_if.h"
#include <stdio.h>
#include <string.h>

#define MEASUREMENT_TIMEOUT_MS 500U
#define I2C_READ_RETRY_DELAY_MS 100U
#define USB_REPLY_TIMEOUT_MS 1000U
/* Der Sensor berücksichtigt den hier eingestellten Distanzoffset. */
#define SENSOR_OFFSET_MM ((int16_t)6)

/* Zustände der Distanzmessung und der USB-Antwort. */
typedef enum
{
  IDLE,
  MEASURING,
  READ_RETRY_WAIT,
  READ_RETRY,
  REPLY_PENDING,
  REPLY_SENDING
} SensorAppState;
static SensorAppState state;
static uint8_t continuous;
/* Vorgemerkter Start nach USB-Freigabe: 1 = Einzelmessung, 2 = Dauerbetrieb. */
static uint8_t pending_start;
static uint8_t pending_single;
static uint8_t stop_error;
static VL53L4CD_Object_t sensor;
static uint8_t bus_registered;
static uint32_t started_at;
static uint16_t last_distance = SENSOR_DISTANCE_INVALID;
/* USB CDC nutzt diesen Puffer bis zum Abschluss der Übertragung. */
static char reply[128];

/* USB-Antworten und Fehlerbehandlung. */
static void ReplyReady(void)
{
  started_at = HAL_GetTick();
  state = REPLY_PENDING;
}

static void ReplyError(const char *reason)
{
  last_distance = SENSOR_DISTANCE_INVALID;
  (void)snprintf(reply, sizeof(reply), "ERROR TOF %s\r\n", reason);
  ReplyReady();
}

static void MeasurementError(const char *reason)
{
  continuous = 0U;
  pending_start = 0U;
  pending_single = 0U;
  if (sensor.IsRanging != 0U)
  {
    (void)VL53L4CD_Stop(&sensor);
  }
  sensor.IsInitialized = 0U;
  ReplyError(reason);
}

/* Sensor initialisieren und Messung starten. */
static uint8_t InitSensor(void)
{
  uint32_t id = 0U;
  VL53L4CD_IO_t io = {
    .Init = BSP_I2C1_Init,
    .DeInit = BSP_I2C1_DeInit,
    .Address = VL53L4CD_DEVICE_ADDRESS,
    .WriteReg = BSP_I2C1_Send,
    .ReadReg = BSP_I2C1_Recv,
    .GetTick = BSP_GetTick
  };

  /* XSHUT ist aktiv LOW. Ein LOW-Impuls startet den Sensor neu. */
  HAL_GPIO_WritePin(SHUT_TOF_GPIO_Port, SHUT_TOF_Pin, GPIO_PIN_RESET);
  HAL_Delay(2U);
  HAL_GPIO_WritePin(SHUT_TOF_GPIO_Port, SHUT_TOF_Pin, GPIO_PIN_SET);
  HAL_Delay(10U);

  if (bus_registered == 0U)
  {
    if (VL53L4CD_RegisterBusIO(&sensor, &io) != VL53L4CD_OK)
    {
      (void)BSP_I2C1_DeInit();
      ReplyError("I2C_INIT");
      return 0U;
    }
    bus_registered = 1U;
  }
  /* Sensor-ID prüfen, bevor der Treiber die Konfiguration lädt. */
  if ((VL53L4CD_ReadID(&sensor, &id) != VL53L4CD_OK) || (id != VL53L4CD_ID))
  {
    ReplyError("NOT_FOUND");
    return 0U;
  }
  if (VL53L4CD_Init(&sensor) != VL53L4CD_OK)
  {
    ReplyError("INIT");
    return 0U;
  }
  /* Nach der Initialisierung den Offset erneut setzen. */
  if (VL53L4CD_SetOffset(&sensor, SENSOR_OFFSET_MM) != VL53L4CD_ERROR_NONE)
  {
    sensor.IsInitialized = 0U;
    ReplyError("OFFSET");
    return 0U;
  }
  return 1U;
}

static void BeginMeasurement(uint8_t stream)
{
  if (state != IDLE)
  {
    return;
  }
  if ((sensor.IsInitialized == 0U) && (InitSensor() == 0U))
  {
    return;
  }
  /* Alte Bereitschaftsmeldung löschen, damit ein frischer Messwert folgt. */
  if ((VL53L4CD_ClearInterrupt(&sensor) != VL53L4CD_ERROR_NONE) ||
      (VL53L4CD_Start(&sensor, stream ? VL53L4CD_MODE_ASYNC_CONTINUOUS :
                                      VL53L4CD_MODE_ASYNC_ONESHOT) != VL53L4CD_OK))
  {
    MeasurementError("START");
    return;
  }
  continuous = stream;
  started_at = HAL_GetTick();
  state = MEASURING;
}

/* Messaufträge aus der Hauptschleife. */
void SensorApp_Stop(void)
{
  continuous = 0U;
  pending_start = 0U;
  pending_single = 0U;
  if ((sensor.IsRanging != 0U) && (VL53L4CD_Stop(&sensor) != VL53L4CD_OK))
  {
    sensor.IsInitialized = 0U;
    stop_error = 1U;
  }
  /* Ungesendete Antworten verwerfen. Laufende USB-Übertragungen behalten ihren Puffer. */
  if (state != REPLY_SENDING)
  {
    state = IDLE;
  }
}

void SensorApp_StartContinuous(void)
{
  if (continuous != 0U)
  {
    return;
  }
  pending_single = 0U;
  /* Im Leerlauf haben Stoppfehler Vorrang vor neuen Aufträgen. */
  if ((state == IDLE) && (stop_error == 0U))
  {
    BeginMeasurement(1U);
  }
  else
  {
    pending_start = 2U;
  }
}

void SensorApp_Measure(void)
{
  if (continuous != 0U)
  {
    /* Befehl 3 ersetzt die Dauermessung durch eine frische Einzelmessung. */
    SensorApp_Stop();
    pending_start = 1U;
  }
  else if ((state == IDLE) && (stop_error == 0U))
  {
    BeginMeasurement(0U);
  }
  else if (pending_single < 15U)
  {
    /* Weitere Einzelaufträge bis zur nächsten freien Messung vormerken. */
    ++pending_single;
  }
}

/* Zustandsautomat für Messung und USB-Übertragung. */
void SensorApp_Process(void)
{
  /* USB-Sendepuffer freigeben und bei Dauerbetrieb weiter messen. */
  if (state == REPLY_SENDING)
  {
    if (CDC_IsTxBusy_FS() != 0U)
    {
      return;
    }
    state = IDLE;
    if (continuous != 0U)
    {
      started_at = HAL_GetTick();
      state = MEASURING;
    }
  }

  if ((state == IDLE) && (stop_error != 0U))
  {
    stop_error = 0U;
    pending_start = 0U;
    pending_single = 0U;
    ReplyError("STOP");
  }

  if ((state == IDLE) && (pending_start != 0U))
  {
    uint8_t stream = (pending_start == 2U) ? 1U : 0U;
    pending_start = 0U;
    BeginMeasurement(stream);
  }

  if ((state == IDLE) && (pending_single != 0U))
  {
    --pending_single;
    BeginMeasurement(0U);
  }

  /* Nach dem ersten I2C-Fehler 100 ms warten und die Abfrage erneut versuchen. */
  if (state == READ_RETRY_WAIT)
  {
    if ((uint32_t)(HAL_GetTick() - started_at) < I2C_READ_RETRY_DELAY_MS)
    {
      return;
    }
    started_at = HAL_GetTick();
    state = READ_RETRY;
  }

  if ((state == MEASURING) || (state == READ_RETRY))
  {
    uint8_t ready = 0U;
    VL53L4CD_Result_t result = {0};

    /* Messbereitschaft einmal pro Schleifendurchlauf über den ST-Treiber abfragen. */
    if (VL53L4CD_CheckForDataReady(&sensor, &ready) != VL53L4CD_ERROR_NONE)
    {
      if (state == MEASURING)
      {
        started_at = HAL_GetTick();
        state = READ_RETRY_WAIT;
      }
      else
      {
        MeasurementError("I2C_READ");
      }
    }
    else if (ready != 0U)
    {
      int32_t read_status = VL53L4CD_GetDistance(&sensor, &result);
      /* Der ST-Treiber quittiert gelesene Werte im Dauerbetrieb. */
      int32_t stop_status = (continuous != 0U) ? VL53L4CD_OK : VL53L4CD_Stop(&sensor);
      if ((read_status != VL53L4CD_OK) || (stop_status != VL53L4CD_OK))
      {
        MeasurementError("READ_OR_STOP");
      }
      else if (result.ZoneResult[0].Status[0] != 0U)
      {
        last_distance = SENSOR_DISTANCE_INVALID;
        (void)snprintf(reply, sizeof(reply), "Out of Range=%lu\r\n",
                       (unsigned long)result.ZoneResult[0].Status[0]);
        ReplyReady();
      }
      else
      {
        last_distance = (uint16_t)result.ZoneResult[0].Distance[0];
    	  (void)snprintf(reply, sizeof(reply), "D: %lumm\r\n",
                       (unsigned long)result.ZoneResult[0].Distance[0]);
        ReplyReady();
      }
    }
    else if ((uint32_t)(HAL_GetTick() - started_at) >= MEASUREMENT_TIMEOUT_MS)
    {
      MeasurementError("TIMEOUT");
    }
  }

  /* Vorbereitete Antwort zur Übertragung an USB übergeben. */
  if (state == REPLY_PENDING)
  {
    if (CDC_Transmit_FS((uint8_t *)reply, (uint16_t)strlen(reply)) == USBD_OK)
    {
      state = REPLY_SENDING;
    }
    else if ((uint32_t)(HAL_GetTick() - started_at) >= USB_REPLY_TIMEOUT_MS)
    {
      /* Ohne USB-Annahme nach Ablauf der Frist den Messbetrieb beenden. */
      SensorApp_Stop();
    }
  }

}

/* Zustand und zuletzt gespeicherter Distanzwert für andere Module. */
uint8_t SensorApp_IsBusy(void)
{
  return ((state != IDLE) || (pending_start != 0U) ||
          (pending_single != 0U) || (stop_error != 0U)) ? 1U : 0U;
}

uint16_t SensorApp_GetLastDistance(void)
{
  return last_distance;
}
