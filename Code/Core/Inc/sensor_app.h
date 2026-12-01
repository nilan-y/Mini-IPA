#ifndef SENSOR_APP_H
#define SENSOR_APP_H

#include <stdint.h>

#define SENSOR_DISTANCE_INVALID UINT16_MAX

/* Schnittstelle für Dauerbetrieb, Stopp und Einzelmessung in der Hauptschleife. */
void SensorApp_StartContinuous(void);
void SensorApp_Stop(void);
void SensorApp_Measure(void);
void SensorApp_Process(void);
uint8_t SensorApp_IsBusy(void);
/* Letzte Distanz in mm oder SENSOR_DISTANCE_INVALID bei fehlendem oder ungültigem Wert. */
uint16_t SensorApp_GetLastDistance(void);

#endif
