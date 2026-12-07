#ifndef __CONFIGSTORE_H
#define __CONFIGSTORE_H

#include <stdint.h>

/*
 * ConfigStore - power-loss safe storage of the Bluetooth-tunable settings
 * on STM32F103C8 on-chip Flash.
 *
 * Two 1-KB pages at the end of the 64-KB Flash are reserved as a wear-levelled
 * ring. Each Save appends a small record (Magic+Seq+Version+data+CRC+ValidFlag);
 * the ValidFlag halfword is programmed last, so a record only becomes valid
 * after it is fully written. The newer Seq wins on Load, and the current page
 * is always switched to after an erase-only-on-other-page cycle, so a power cut
 * never loses the previous good configuration.
 */

#define CONFIG_VERSION 1U          /* increment and ignore old records if layout changes */

#pragma pack(push, 1)
typedef struct {
    uint8_t LedMode;          /* 0: motion flash, 1: continuous flash, 2: always on */
    uint8_t BrightnessMax;    /* 0..100 */
    uint8_t BrightnessMin;    /* 0..100 */
    uint8_t FlashLastTime;    /* flash duration in 0.1s units */
    uint8_t FlashGapTime;     /* gap after cycle in 0.1s units */
    uint8_t FlashCountSet;    /* flash count */
    uint8_t MotionThr;        /* MPU6050 MOT_THR raw value, 0..255 */
    uint8_t Reserved;         /* keep 0 */
} ConfigData_t;
#pragma pack(pop)

/* Returns 1 and fills *Out if a valid saved config exists, otherwise 0. */
uint8_t ConfigStore_Load(ConfigData_t *Out);

/* Writes NewCfg to internal Flash. Returns 1 on success, 0 on failure.
   Silently skips the write when NewCfg equals the already stored values. */
uint8_t ConfigStore_Save(const ConfigData_t *NewCfg);
void    ConfigStore_RequestSave(const ConfigData_t *NewCfg);
uint8_t ConfigStore_IsPending(void);
uint8_t ConfigStore_FlushPending(void);

/*
 * Serializes Cfg into a NUL-terminated ASCII line for host-side sync, e.g.:
 *   "mode=0;max=50;min=0;last=10;gap=0;cot=3;sens=8\r\n"
 * Returns the number of characters written (excluding the NUL),
 * or 0 when Buffer is too small.
 */
uint16_t ConfigStore_Serialize(const ConfigData_t *Cfg, char *Buffer, uint16_t Size);

#endif
