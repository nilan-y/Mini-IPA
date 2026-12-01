#ifndef USB_COMMANDS_H
#define USB_COMMANDS_H

#include <stdint.h>

/* USB-Interrupt: ASCII-Zahlen von 1 bis 99 entgegennehmen. CR oder LF schliesst die Zeile ab. */
void USB_Commands_Receive(const uint8_t *data, uint32_t length);
void USB_Commands_ResetRx(void);

/* Hauptschleife: 1 mit dem nächsten Befehl, bei leerem Puffer 0. */
uint8_t USB_Commands_Read(uint8_t *command);

#endif
