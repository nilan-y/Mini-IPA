/* Sensoranwendung und CDC-Funktionen mit simulierten Hardwarezugriffen prüfen. */
#include "main.h"
#include "custom_bus.h"
#include "sensor_app.h"
#include "usb_commands.h"
#include "usbd_cdc_if.h"
#include "vl53l4cd_api.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

USBD_HandleTypeDef hUsbDeviceFS;
static USBD_CDC_HandleTypeDef cdc;
static uint32_t tick;
static GPIO_PinState usb_led;
static int32_t bus_status, init_status, start_status, read_status, stop_status;
static uint8_t ready, io_error;
static uint8_t offset_status, offset_applied;
static unsigned int offset_calls;
static uint32_t device_id = VL53L4CD_ID;
static uint32_t distance_mm = 123U, range_status;
static unsigned int bus_inits, bus_deinits, sensor_inits, starts, stops, clears;
static unsigned int transmissions, ready_checks;
static VL53L4CD_Object_t *active_sensor;

uint32_t HAL_GetTick(void) { return tick; }
void HAL_Delay(uint32_t delay) { tick += delay; }
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState value)
{
  if ((port == LED_USB_GPIO_Port) && (pin == LED_USB_Pin)) usb_led = value;
}
int32_t BSP_I2C1_Init(void) { ++bus_inits; return bus_status; }
int32_t BSP_I2C1_DeInit(void) { ++bus_deinits; return 0; }
int32_t BSP_GetTick(void) { return (int32_t)tick; }
int32_t BSP_I2C1_Send(uint16_t a, uint8_t *d, uint16_t n) { return 0; }
int32_t BSP_I2C1_Recv(uint16_t a, uint8_t *d, uint16_t n) { return 0; }

int32_t VL53L4CD_RegisterBusIO(VL53L4CD_Object_t *s, VL53L4CD_IO_t *io)
{
  assert(io->Address == VL53L4CD_DEVICE_ADDRESS);
  assert(io->WriteReg == BSP_I2C1_Send && io->ReadReg == BSP_I2C1_Recv);
  s->IO = *io;
  return io->Init();
}
int32_t VL53L4CD_ReadID(VL53L4CD_Object_t *s, uint32_t *id)
{ *id = device_id; return 0; }
int32_t VL53L4CD_Init(VL53L4CD_Object_t *s)
{
  ++sensor_inits;
  offset_applied = 0U;
  s->IsInitialized = (init_status == 0);
  return init_status;
}
VL53L4CD_Error VL53L4CD_SetOffset(Dev_t s, int16_t offset)
{
  assert(s->IsInitialized != 0U);
  assert(offset == 6);
  ++offset_calls;
  offset_applied = (offset_status == 0U);
  return offset_status;
}
int32_t VL53L4CD_Start(VL53L4CD_Object_t *s, uint32_t mode)
{
  assert((mode == VL53L4CD_MODE_ASYNC_ONESHOT) ||
         (mode == VL53L4CD_MODE_ASYNC_CONTINUOUS));
  /* Nach jeder Initialisierung muss der Offset vor dem Messstart gesetzt sein. */
  assert(offset_applied != 0U);
  ++starts;
  active_sensor = s;
  if (start_status == 0)
  {
    s->IsRanging = 1U;
    s->IsContinuous = (mode == VL53L4CD_MODE_ASYNC_CONTINUOUS);
  }
  return start_status;
}
int32_t VL53L4CD_Stop(VL53L4CD_Object_t *s)
{
  ++stops;
  if (stop_status == 0) s->IsRanging = 0U;
  return stop_status;
}
VL53L4CD_Error VL53L4CD_ClearInterrupt(Dev_t s) { ++clears; return 0; }
VL53L4CD_Error VL53L4CD_CheckForDataReady(Dev_t s, uint8_t *value)
{ ++ready_checks; *value = ready; return io_error; }
int32_t VL53L4CD_GetDistance(VL53L4CD_Object_t *s, VL53L4CD_Result_t *r)
{
  r->ZoneResult[0].Distance[0] = distance_mm;
  r->ZoneResult[0].Status[0] = range_status;
  /* Der ST-Treiber quittiert Ergebnisse im Dauerbetrieb mit ClearInterrupt. */
  if ((read_status == 0) && s->IsContinuous) ++clears;
  return read_status;
}

uint8_t USBD_CDC_SetTxBuffer(USBD_HandleTypeDef *d, uint8_t *p, uint16_t n)
{ cdc.TxBuffer = p; cdc.TxLength = n; return USBD_OK; }
uint8_t USBD_CDC_SetRxBuffer(USBD_HandleTypeDef *d, uint8_t *p)
{ cdc.RxBuffer = p; return USBD_OK; }
uint8_t USBD_CDC_ReceivePacket(USBD_HandleTypeDef *d) { return USBD_OK; }
uint8_t USBD_CDC_TransmitPacket(USBD_HandleTypeDef *d)
{ ++transmissions; cdc.TxState = 1U; return USBD_OK; }

static void expect_reply(const char *expected)
{
  SensorApp_Process();
  assert(cdc.TxState == 1U);
  assert(cdc.TxLength == strlen(expected));
  assert(memcmp(cdc.TxBuffer, expected, cdc.TxLength) == 0);
  assert(SensorApp_IsBusy());
  /* Während USB sendet, den Puffer erhalten und keine weitere Einzelmessung starten. */
  unsigned int before = starts;
  SensorApp_Process();
  assert(starts == before);
  assert(memcmp(cdc.TxBuffer, expected, cdc.TxLength) == 0);
  cdc.TxState = 0U; /* Ende der Übertragung simulieren. */
  SensorApp_Process();
  assert(!SensorApp_IsBusy());
}

int main(void)
{
  assert(SensorApp_GetLastDistance() == SENSOR_DISTANCE_INVALID);
  uint8_t data[] = "1\n";
  uint32_t length = 2U;
  uint8_t command;
  tick = 1000U;
  assert(CDC_Transmit_FS(data, 2U) == USBD_FAIL); /* Zugriff über einen Nullzeiger ausschliessen. */
  hUsbDeviceFS.pClassData = &cdc;
  hUsbDeviceFS.dev_state = USBD_STATE_CONFIGURED;
  assert(USBD_Interface_fops_FS.Init() == USBD_OK);
  assert(USBD_Interface_fops_FS.Receive(data, &length) == USBD_OK);
  assert(USB_Commands_Read(&command) && command == 1U);
  assert(usb_led == GPIO_PIN_SET);
  CDC_ProcessActivity_FS();
  tick += 99U;
  CDC_ProcessActivity_FS();
  assert(usb_led == GPIO_PIN_SET);
  ++tick;
  CDC_ProcessActivity_FS();
  assert(usb_led == GPIO_PIN_RESET);

  bus_status = -1;
  SensorApp_Measure();
  expect_reply("ERROR TOF I2C_INIT\r\n");
  assert(bus_inits == 1U && bus_deinits == 1U);
  bus_status = 0;
  device_id = 0;
  SensorApp_Measure();
  expect_reply("ERROR TOF NOT_FOUND\r\n");
  assert(sensor_inits == 0U);
  device_id = VL53L4CD_ID;
  init_status = -1;
  SensorApp_Measure();
  expect_reply("ERROR TOF INIT\r\n");
  assert(offset_calls == 0U);
  init_status = 0;
  offset_status = 1U;
  SensorApp_Measure();
  expect_reply("ERROR TOF OFFSET\r\n");
  assert(starts == 0U && offset_calls == 1U);
  offset_status = 0U;
  SensorApp_Measure();
  assert(offset_calls == 2U);
  assert(starts == 1U && clears == 1U);
  ready = 0;
  SensorApp_Process();
  assert(cdc.TxState == 0U && SensorApp_IsBusy());
  ready = 1;
  expect_reply("D: 123mm\r\n");
  assert(SensorApp_GetLastDistance() == 123U);
  assert(stops == 1U && usb_led == GPIO_PIN_SET);

  /* Ein weiterer Tastendruck löscht die alte Bereitschaftsmeldung und erfasst einen frischen Wert. */
  unsigned int previous_inits = sensor_inits;
  unsigned int previous_offsets = offset_calls;
  distance_mm = 456U;
  SensorApp_Measure();
  expect_reply("D: 456mm\r\n");
  assert(SensorApp_GetLastDistance() == 456U);
  assert(clears == 2U && sensor_inits == previous_inits && bus_inits == 2U);
  assert(offset_calls == previous_offsets);
  range_status = 4;
  SensorApp_Measure();
  expect_reply("Out of Range=4\r\n");
  assert(SensorApp_GetLastDistance() == SENSOR_DISTANCE_INVALID);
  range_status = 0;

  /* Messfrist und LED-Zeit auch beim Überlauf des HAL-Zählers prüfen. */
  tick = UINT32_MAX - 200U;
  ready = 0;
  SensorApp_Measure();
  tick += 500U;
  expect_reply("ERROR TOF TIMEOUT\r\n");
  assert(SensorApp_GetLastDistance() == SENSOR_DISTANCE_INVALID);
  CDC_ProcessActivity_FS();
  tick += 100U;
  CDC_ProcessActivity_FS();
  assert(usb_led == GPIO_PIN_RESET);

  SensorApp_Measure();
  io_error = 1;
  assert(offset_calls == previous_offsets + 1U);
  unsigned int checks_before = ready_checks;
  unsigned int inits_before_retry = sensor_inits;
  unsigned int stops_before_retry = stops;
  SensorApp_Process(); /* Der erste Fehler merkt eine erneute Abfrage vor. */
  assert(ready_checks == checks_before + 1U && cdc.TxState == 0U);
  tick += 99U;
  SensorApp_Process();
  assert(ready_checks == checks_before + 1U && SensorApp_IsBusy());
  ++tick;
  expect_reply("ERROR TOF I2C_READ\r\n");
  assert(ready_checks == checks_before + 2U);
  assert(sensor_inits == inits_before_retry && stops == stops_before_retry + 1U);
  io_error = 0;
  start_status = -1;
  SensorApp_Measure();
  expect_reply("ERROR TOF START\r\n");
  start_status = 0;
  ready = 1;
  read_status = -1;
  SensorApp_Measure();
  expect_reply("ERROR TOF READ_OR_STOP\r\n");
  read_status = 0;
  stop_status = -1;
  SensorApp_Measure();
  expect_reply("ERROR TOF READ_OR_STOP\r\n");
  stop_status = 0;

  /* USB-Übergabe erneut versuchen, sobald der laufende Transfer den Puffer freigibt. */
  cdc.TxState = 1U;
  uint8_t *previous_buffer = cdc.TxBuffer;
  SensorApp_Measure();
  SensorApp_Process();
  assert(SensorApp_IsBusy() && cdc.TxBuffer == previous_buffer);
  cdc.TxState = 0;
  expect_reply("D: 456mm\r\n");

  tick = UINT32_MAX - 50U;
  assert(CDC_Transmit_FS(data, 2U) == USBD_OK);
  CDC_ProcessActivity_FS();
  tick += 99U;
  CDC_ProcessActivity_FS();
  assert(usb_led == GPIO_PIN_SET);
  ++tick;
  CDC_ProcessActivity_FS();
  assert(usb_led == GPIO_PIN_RESET);
  cdc.TxState = 0U;

  /* Ohne USB-Verbindung wird die Antwort nach Ablauf der Frist verworfen. */
  SensorApp_Measure();
  hUsbDeviceFS.pClassData = NULL;
  SensorApp_Process();
  assert(SensorApp_IsBusy());
  tick += 1000U;
  SensorApp_Process();
  assert(!SensorApp_IsBusy());
  hUsbDeviceFS.pClassData = &cdc;
  ready = 0U;

  /* Ein Messstart liefert mehrere frische Werte im Dauerbetrieb. */
  unsigned int before_starts = starts, before_stops = stops;
  SensorApp_StartContinuous();
  assert(active_sensor->IsContinuous && active_sensor->IsRanging);
  SensorApp_StartContinuous();
  assert(starts == before_starts + 1U);
  for (unsigned int i = 0U; i < 3U; ++i)
  {
    distance_mm = 100U + i;
    char expected[32];
    (void)snprintf(expected, sizeof(expected), "D: %umm\r\n", 100U + i);
    ready = 1U;
    SensorApp_Process();
    assert(cdc.TxState == 1U);
    assert(memcmp(cdc.TxBuffer, expected, cdc.TxLength) == 0);
    SensorApp_StartContinuous(); /* Ein weiterer Befehl 1 startet den Sensor nicht neu. */
    assert(starts == before_starts + 1U && stops == before_stops);
    ready = 0U;
    cdc.TxState = 0U;
    SensorApp_Process();
    assert(SensorApp_IsBusy() && cdc.TxState == 0U);
  }
  SensorApp_Stop(); /* Befehl 2 während der Wartezeit auf einen Messwert. */
  assert(!active_sensor->IsRanging && !SensorApp_IsBusy());
  before_starts = transmissions;
  ready = 1U;
  SensorApp_Process();
  assert(transmissions == before_starts);
  SensorApp_Stop(); /* Wiederholtes Stoppen ist zulässig. */

  /* Stopp beendet die Messung sofort und erhält den laufenden Sendepuffer. */
  SensorApp_StartContinuous();
  SensorApp_Process();
  assert(cdc.TxState == 1U);
  uint8_t saved_reply[80];
  uint32_t saved_length = cdc.TxLength;
  memcpy(saved_reply, cdc.TxBuffer, saved_length);
  SensorApp_Stop();
  assert(!active_sensor->IsRanging);
  before_starts = transmissions;
  SensorApp_Process();
  assert(transmissions == before_starts);
  assert(memcmp(saved_reply, cdc.TxBuffer, saved_length) == 0);
  cdc.TxState = 0U;
  SensorApp_Process();
  assert(!SensorApp_IsBusy() && transmissions == before_starts);

  /* Stopp verwirft auch Antworten, die noch auf USB warten. */
  cdc.TxState = 1U;
  SensorApp_StartContinuous();
  SensorApp_Process();
  SensorApp_Stop();
  cdc.TxState = 0U;
  SensorApp_Process();
  assert(!SensorApp_IsBusy() && transmissions == before_starts);

  /* Befehl 3 wechselt vom Dauerbetrieb zu genau einer frischen Einzelmessung. */
  SensorApp_StartContinuous();
  SensorApp_Process();
  assert(cdc.TxState == 1U);
  memcpy(saved_reply, cdc.TxBuffer, cdc.TxLength);
  saved_length = cdc.TxLength;
  SensorApp_Measure();
  assert(!active_sensor->IsRanging);
  SensorApp_Process();
  assert(memcmp(saved_reply, cdc.TxBuffer, saved_length) == 0);
  ready = 0U;
  cdc.TxState = 0U;
  SensorApp_Process();
  assert(active_sensor->IsRanging && !active_sensor->IsContinuous);
  ready = 1U;
  expect_reply("D: 102mm\r\n");

  /* Ein Stoppfehler beendet den Dauerbetrieb und wird über USB gemeldet. */
  SensorApp_StartContinuous();
  SensorApp_Process();
  stop_status = -1;
  SensorApp_Stop();
  SensorApp_Process();
  cdc.TxState = 0U;
  expect_reply("ERROR TOF STOP\r\n");
  stop_status = 0;

  /* Nach einem Mess-Timeout lässt sich der Dauerbetrieb mit Befehl 1 erneut starten. */
  ready = 0U;
  SensorApp_StartContinuous();
  tick += 500U;
  expect_reply("ERROR TOF TIMEOUT\r\n");
  SensorApp_StartContinuous();
  assert(active_sensor->IsRanging && active_sensor->IsContinuous);
  SensorApp_Stop();
  assert(!SensorApp_IsBusy());

  /* Erneute Abfrage nach 100 ms auch beim Überlauf des HAL-Zählers prüfen. */
  tick = UINT32_MAX - 50U;
  io_error = 1U;
  ready = 1U;
  SensorApp_Measure();
  inits_before_retry = sensor_inits;
  SensorApp_Process();
  checks_before = ready_checks;
  io_error = 0U;
  tick += 99U;
  SensorApp_Process();
  assert(ready_checks == checks_before && cdc.TxState == 0U);
  ++tick;
  expect_reply("D: 102mm\r\n");
  assert(ready_checks == checks_before + 1U && sensor_inits == inits_before_retry);

  /* Der Dauerbetrieb bleibt beim erneuten Versuch aktiv. Befehl 2 bricht ihn ab. */
  io_error = 1U;
  SensorApp_StartContinuous();
  SensorApp_Process();
  tick += 100U;
  io_error = 0U;
  SensorApp_Process();
  assert(cdc.TxState == 1U && active_sensor->IsRanging);
  cdc.TxState = 0U;
  ready = 0U;
  SensorApp_Process();
  io_error = 1U;
  SensorApp_Process();
  checks_before = ready_checks;
  SensorApp_Stop();
  tick += 100U;
  SensorApp_Process();
  assert(!SensorApp_IsBusy() && ready_checks == checks_before && cdc.TxState == 0U);
  io_error = 0U;

  /* Vorgemerkte Einzelaufträge warten auf USB und liefern je einen Messwert. */
  ready = 0U;
  SensorApp_Measure();
  SensorApp_Measure();
  ready = 1U;
  SensorApp_Process();
  assert(cdc.TxState == 1U);
  before_starts = starts;
  ready = 0U;
  cdc.TxState = 0U;
  SensorApp_Process();
  assert(starts == before_starts + 1U && !active_sensor->IsContinuous);
  ready = 1U;
  expect_reply("D: 102mm\r\n");

  /* Stopp bricht laufende Messungen und vorgemerkte Einzelaufträge ab. */
  ready = 0U;
  SensorApp_Measure();
  SensorApp_Measure();
  SensorApp_Stop();
  before_starts = starts;
  SensorApp_Process();
  assert(starts == before_starts && !SensorApp_IsBusy());
  puts("Sensor/USB integration tests passed");
  return 0;
}
