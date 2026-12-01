/* Hosttest für den USB-Befehlsparser. Compileraufruf siehe README_USB.md. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "usb_commands.h"

static void receive(const char *text)
{
  USB_Commands_Receive((const uint8_t *)text, (uint32_t)strlen(text));
}

static void expect(uint8_t expected)
{
  uint8_t actual = 0U;
  assert(USB_Commands_Read(&actual) == 1U);
  assert(actual == expected);
}

static void expect_empty(void)
{
  uint8_t command;
  assert(USB_Commands_Read(&command) == 0U);
}

int main(void)
{
  expect_empty();
  receive("1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n");
  for (uint8_t i = 1U; i <= 10U; ++i)
  {
    expect(i);
  }
  expect_empty();

  /* Befehl 10 muss auch über USB-Paketgrenzen hinweg zusammenbleiben. */
  receive("1");
  expect_empty();
  receive("0");
  expect_empty();
  receive("\r");
  expect(10U);
  receive("\n2\r\n3\r4\n\n");
  expect(2U);
  expect(3U);
  expect(4U);
  expect_empty();

  /* Ungültige Zeilen vollständig verwerfen und die nächste gültige Zeile annehmen. */
  /* Der Parser nimmt auch zweistellige Zahlen über 10 an. */
  receive("11\n99\n");
  expect(11U);
  expect(99U);
  receive("0\n100\n-1\nabc\n1x\n 2\n99999999999999999\n");
  const uint8_t binary[] = {0U, '1', '\n', 0xffU, '\n'};
  USB_Commands_Receive(binary, sizeof(binary));
  expect_empty();
  receive("5\n");
  expect(5U);

  /* Bei der USB-Neuanmeldung einen unvollständigen Befehl verwerfen. */
  receive("1");
  USB_Commands_ResetRx();
  receive("0\n6\n");
  expect(6U);
  expect_empty();

  /* Ringpuffer mehrfach umlaufen lassen und die Entnahmereihenfolge prüfen. */
  for (unsigned int round = 0U; round < 40U; ++round)
  {
    receive("7\n8\n9\n10\n");
    for (uint8_t i = 7U; i <= 10U; ++i)
    {
      expect(i);
    }
  }

  /* Ein voller Puffer verwirft neue Befehle und erhält vorgemerkte Einträge. */
  for (unsigned int i = 0U; i < 15U; ++i)
  {
    receive("1\n");
  }
  receive("10\n");
  for (unsigned int i = 0U; i < 15U; ++i)
  {
    expect(1U);
  }
  expect_empty();
  receive("10\n");
  expect(10U);

  puts("USB command tests passed");
  return 0;
}
