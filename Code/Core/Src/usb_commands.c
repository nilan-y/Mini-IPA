#include "usb_commands.h"

/* Ringpuffer mit 15 nutzbaren Plätzen. Der USB-Interrupt schreibt nur den
 * Kopfindex, die Hauptschleife nur den Leseindex. Bei vollem Puffer wird
 * der neue Befehl verworfen. Der Kopfindex folgt erst nach dem Datenbyte.
 */
#define COMMAND_QUEUE_SIZE 16U
static volatile uint8_t command_queue[COMMAND_QUEUE_SIZE];
static volatile uint8_t queue_head;
static volatile uint8_t queue_tail;

/* Zwischenstand einer Befehlszeile über mehrere USB-Pakete hinweg. */
static uint8_t rx_value;
static uint8_t rx_digits;
static uint8_t rx_invalid;

void USB_Commands_ResetRx(void)
{
  rx_value = 0U;
  rx_digits = 0U;
  rx_invalid = 0U;
}

/* Dezimalzahl aus ASCII-Ziffern bilden. CR und LF schliessen die Zeile ab. */
void USB_Commands_Receive(const uint8_t *data, uint32_t length)
{
  for (uint32_t i = 0U; i < length; ++i)
  {
    uint8_t byte = data[i];

    if ((byte == '\r') || (byte == '\n'))
    {
      if ((rx_invalid == 0U) && (rx_digits != 0U) &&
          (rx_value >= 1U))
      {
        uint8_t next = (uint8_t)((queue_head + 1U) % COMMAND_QUEUE_SIZE);
        if (next != queue_tail)
        {
          command_queue[queue_head] = rx_value;
          queue_head = next;
        }
      }
      USB_Commands_ResetRx();
    }
    else if ((rx_invalid == 0U) && (byte >= '0') && (byte <= '9') &&
             (rx_digits < 2U))
    {
      rx_value = (uint8_t)(rx_value * 10U + (byte - '0'));
      ++rx_digits;
    }
    else
    {
      /* Ungültige Eingabe bis zum nächsten Zeilenende verwerfen. */
      rx_invalid = 1U;
    }
  }
}

/* Ältesten Befehl in der Hauptschleife aus dem Ringpuffer holen. */
uint8_t USB_Commands_Read(uint8_t *command)
{
  if (queue_tail == queue_head)
  {
    return 0U;
  }

  *command = command_queue[queue_tail];
  queue_tail = (uint8_t)((queue_tail + 1U) % COMMAND_QUEUE_SIZE);
  return 1U;
}
