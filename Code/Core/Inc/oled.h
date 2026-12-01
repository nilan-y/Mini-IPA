/**
 * Texttreiber für ein 128×64-OLED (SSD1315/SSD1306).
 * Der Treiber schreibt Zeichen direkt in den Bildspeicher.
 * Raster: 20 Textspalten und 8 Pages. Eine 2×-Zelle belegt 12×16 Pixel.
 * Vor OLED_Init() den gemeinsamen I2C-Bus über BSP_I2C1_Init() starten.
 */
#ifndef OLED_H
#define OLED_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* ---- Konfiguration -------------------------------------------------------- */
#define OLED_I2C_ADDR        0x3C   /* 7-Bit-Adresse: 0x3C (SA0 = GND) oder 0x3D (SA0 = VCC) */
#define OLED_ROTATE_180      0      /* 1 = Bild um 180 Grad drehen */

/* 0 = HAL-Buszugriff, 1 = eigene Busfunktionen für OLED_PortWrite und OLED_PortDelayMs. */
#ifndef OLED_PORT_CUSTOM
#define OLED_PORT_CUSTOM     0
#endif
#define OLED_I2C_HANDLE      hi2c1  /* HAL-Handle aus custom_bus.c */
#define OLED_I2C_TIMEOUT_MS  50U    /* Zeitlimit pro I2C-Transaktion */

/* ---- Textraster ----------------------------------------------------------------- */
#define OLED_COLS            20
#define OLED_ROWS            8

/* ---- Öffentliche Schnittstelle ------------------------------------------------------------------ */
int32_t OLED_Init(void);                             /* 0 = Erfolg, -1 = keine Bestätigung oder Busfehler */
void    OLED_Clear(void);
void    OLED_ClearRow(uint8_t row);
void    OLED_SetContrast(uint8_t contrast);          /* 0..255 */
void    OLED_Power(uint8_t on);                      /* 1 = ein, 0 = aus. Bildspeicher bleibt erhalten. */

/* Spalte 0..19, Page 0..7. Text am rechten Rand abschneiden. */
void 	OLED_Command(uint8_t reg,uint8_t cmd);
void    OLED_Print(uint8_t col, uint8_t row, const char *str);
void    OLED_Printf(uint8_t col, uint8_t row, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

/* Doppelte Grösse (12×16 Pixel) über zwei Pages, Start-Page 0..6. */
void    OLED_Print2x(uint8_t col, uint8_t row, const char *str);
void    OLED_Printf2x(uint8_t col, uint8_t row, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

/* ---- I2C-Anbindung -------- */
/* Busfolge: START, Adresse+W, Steuerbyte, Nutzdaten, STOP.
 * Steuerbyte 0x00 für Befehle, 0x40 für Bilddaten. Rückgabe: 0 oder -1. */
int32_t OLED_PortWrite(uint8_t ctrl, const uint8_t *data, uint16_t len);
void    OLED_PortDelayMs(uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* OLED_H */
