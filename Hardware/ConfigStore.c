#include "ConfigStore.h"
#include "stm32f10x_flash.h"

#include <string.h>
#include <stdio.h>

/* ------------------------------------------------------------------ */
/* Flash layout of the reserved 2-KB config area (within 64-KB Flash)  */
/* ------------------------------------------------------------------ */
#define CONFIG_FLASH_END      0x08010000UL   /* 64 KB: 0x08000000..0x0800FFFF */
#define CONFIG_PAGE_SIZE      0x00000400UL   /* medium-density 1 KB page */
#define CONFIG_PAGE_A         (CONFIG_FLASH_END - 2UL * CONFIG_PAGE_SIZE) /* 0x0800F800 */
#define CONFIG_PAGE_B         (CONFIG_FLASH_END - 1UL * CONFIG_PAGE_SIZE) /* 0x0800FC00 */

#define CONFIG_MAGIC          0x30435455UL   /* arbitrary signature */
#define CONFIG_VALID_FLAG     0xA55AU
#define CONFIG_CRC_LEN        18U            /* Magic + Seq + Version + Data */
#define CONFIG_RECORD_SIZE    22U
#define CONFIG_RECORDS_PER_PAGE (CONFIG_PAGE_SIZE / CONFIG_RECORD_SIZE) /* 46 */

#pragma pack(push, 1)
typedef struct {
    uint32_t     Magic;       /* offset 0  */
    uint32_t     Seq;         /* offset 4  */
    uint16_t     Version;     /* offset 8  */
    ConfigData_t Data;        /* offset 10 (8 bytes) */
    uint16_t     Crc16;       /* offset 18 */
    uint16_t     ValidFlag;   /* offset 20, programmed last */
} ConfigRecord_t;
#pragma pack(pop)

/* Compile-time guard: record layout must stay 22 bytes. */
typedef char CfgRecSizeCheck[(sizeof(ConfigRecord_t) == CONFIG_RECORD_SIZE) ? 1 : -1];

static const uint32_t ConfigPages[2] = { CONFIG_PAGE_A, CONFIG_PAGE_B };

/* Pending (debounced) save state. */
static volatile uint8_t  PendingFlag = 0U;
static ConfigData_t      PendingCfg;

/* ------------------------------------------------------------------ */
/* CRC-16/CCITT (bit-wise, no 512-byte table, keeps RAM small)         */
/* ------------------------------------------------------------------ */
static uint16_t ConfigStore_Crc16(const uint8_t *Data, uint16_t Len)
{
    uint16_t crc = 0xFFFFU;
    uint16_t i;
    uint8_t  bit;

    while (Len-- != 0U) {
        crc ^= (uint16_t)((uint16_t)(*Data++) << 8U);
        for (i = 0U; i < 8U; i++) {
            bit = (uint8_t)(crc & 0x8000U);
            crc <<= 1U;
            if (bit != 0U) {
                crc ^= 0x1021U;
            }
        }
    }
    return crc;
}

/* ------------------------------------------------------------------ */
/* Flash helpers                                                       */
/* ------------------------------------------------------------------ */
static uint8_t ConfigStore_SlotEmpty(uint32_t Addr)
{
    return (*(volatile uint16_t *)Addr == 0xFFFFU) &&
           (*(volatile uint16_t *)(Addr + 2U) == 0xFFFFU);
}

static uint8_t ConfigStore_RecordValid(const ConfigRecord_t *Rec)
{
    if (Rec->Magic != CONFIG_MAGIC) return 0U;
    if (Rec->Version != CONFIG_VERSION) return 0U;
    if (Rec->ValidFlag != CONFIG_VALID_FLAG) return 0U;
    if (ConfigStore_Crc16((const uint8_t *)Rec, CONFIG_CRC_LEN) != Rec->Crc16) return 0U;
    return 1U;
}

static uint8_t ConfigStore_NextFreeSlot(uint32_t Page, uint32_t *OutAddr)
{
    uint32_t i;
    for (i = 0U; i < CONFIG_RECORDS_PER_PAGE; i++) {
        uint32_t Addr = Page + i * CONFIG_RECORD_SIZE;
        if (ConfigStore_SlotEmpty(Addr)) {
            *OutAddr = Addr;
            return 1U;
        }
    }
    return 0U;
}

/* Returns pointer to the valid record with the highest Seq, or NULL. */
static const ConfigRecord_t *ConfigStore_FindBest(void)
{
    const ConfigRecord_t *Best = NULL;
    uint32_t BestSeq = 0U;
    uint32_t p, i;

    for (p = 0U; p < 2U; p++) {
        for (i = 0U; i < CONFIG_RECORDS_PER_PAGE; i++) {
            const ConfigRecord_t *Rec =
                (const ConfigRecord_t *)(ConfigPages[p] + i * CONFIG_RECORD_SIZE);
            if (ConfigStore_RecordValid(Rec) &&
                (Best == NULL || Rec->Seq > BestSeq)) {
                Best = Rec;
                BestSeq = Rec->Seq;
            }
        }
    }
    return Best;
}

static uint32_t ConfigStore_PageOf(const ConfigRecord_t *Rec)
{
    if ((uint32_t)Rec >= CONFIG_PAGE_B) {
        return CONFIG_PAGE_B;
    }
    return CONFIG_PAGE_A;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */
uint8_t ConfigStore_Load(ConfigData_t *Out)
{
    const ConfigRecord_t *Best;

    if (Out == NULL) return 0U;
    Best = ConfigStore_FindBest();
    if (Best == NULL) return 0U;

    *Out = Best->Data;
    return 1U;
}

uint8_t ConfigStore_Save(const ConfigData_t *NewCfg)
{
    ConfigRecord_t       Rec;
    const ConfigRecord_t *Best;
    uint32_t             Target = 0U;
    uint32_t             EraseAddr = 0U;
    uint32_t             OtherPage;
    uint32_t             NextSeq;
    uint32_t             Free = 0U;
    uint8_t              NeedErase = 0U;
    uint8_t              Ok = 1U;
    uint16_t             i;
    uint16_t             HalfWords;
    uint16_t            *Raw;
    uint32_t             BestPage;
    FLASH_Status         St;

    if (NewCfg == NULL) return 0U;

    Best = ConfigStore_FindBest();
    if (Best != NULL) {
        NextSeq = Best->Seq + 1U;

        /* Skip the write when nothing actually changed (reduces wear). */
        if (memcmp(&Best->Data, NewCfg, sizeof(ConfigData_t)) == 0) {
            return 1U;
        }
    } else {
        NextSeq = 1U;
    }

    /* Choose where to write. */
    if (Best != NULL) {
        BestPage = ConfigStore_PageOf(Best);
        OtherPage = (BestPage == CONFIG_PAGE_A) ? CONFIG_PAGE_B : CONFIG_PAGE_A;
        if (ConfigStore_NextFreeSlot(BestPage, &Free) != 0U) {
            Target = Free;
            EraseAddr = 0U;      /* page not full, no erase needed */
            NeedErase = 0U;
        } else {
            /* Current page full: erase the other page and start there. */
            Target = OtherPage;
            EraseAddr = OtherPage;
            NeedErase = 1U;
        }
    } else {
        /* No valid record anywhere. */
        if (ConfigStore_NextFreeSlot(CONFIG_PAGE_A, &Free) != 0U) {
            Target = Free;
            NeedErase = 0U;
        } else if (ConfigStore_NextFreeSlot(CONFIG_PAGE_B, &Free) != 0U) {
            Target = Free;
            NeedErase = 0U;
        } else {
            Target = CONFIG_PAGE_A;
            EraseAddr = CONFIG_PAGE_A;
            NeedErase = 1U;
        }
    }

    /* Build record. CRC covers Magic+Seq+Version+Data (bytes 0..17).
       ValidFlag stays 0xFFFF until it is programmed last. */
    memset(&Rec, 0xFF, sizeof(Rec));
    Rec.Magic = CONFIG_MAGIC;
    Rec.Seq = NextSeq;
    Rec.Version = CONFIG_VERSION;
    Rec.Data = *NewCfg;
    Rec.Data.Reserved = 0U;
    Rec.Crc16 = ConfigStore_Crc16((const uint8_t *)&Rec, CONFIG_CRC_LEN);
    Rec.ValidFlag = 0xFFFFU;

    HalfWords = (uint16_t)(sizeof(Rec) / 2U);
    Raw = (uint16_t *)&Rec;

    FLASH_Unlock();
    __disable_irq();

    if (NeedErase != 0U) {
        St = FLASH_ErasePage(EraseAddr);
        if (St != FLASH_COMPLETE) {
            Ok = 0U;
        }
    }

    if (Ok != 0U) {
        for (i = 0U; i < HalfWords; i++) {
            uint16_t Val = (i == (HalfWords - 1U)) ? CONFIG_VALID_FLAG : Raw[i];
            St = FLASH_ProgramHalfWord(Target + ((uint32_t)i * 2U), Val);
            if (St != FLASH_COMPLETE) {
                Ok = 0U;
                break;
            }
        }
    }

    __enable_irq();
    FLASH_Lock();
    return Ok;
}

/* ------------------------------------------------------------------ */
/* Debounced / delayed save API                                         */
/* ------------------------------------------------------------------ */
void ConfigStore_RequestSave(const ConfigData_t *NewCfg)
{
    if (NewCfg == NULL) return;
    PendingCfg = *NewCfg;
    PendingCfg.Reserved = 0U;
    PendingFlag = 1U;
}

uint8_t ConfigStore_IsPending(void)
{
    return PendingFlag;
}

uint8_t ConfigStore_FlushPending(void)
{
    uint8_t Ok;

    if (PendingFlag == 0U) {
        return 1U;
    }

    Ok = ConfigStore_Save(&PendingCfg);
    if (Ok != 0U) {
        PendingFlag = 0U;
    }
    return Ok;
}

uint16_t ConfigStore_Serialize(const ConfigData_t *Cfg, char *Buffer, uint16_t Size)
{
    int n;

    if (Cfg == NULL || Buffer == NULL || Size < 2U) return 0U;

    n = snprintf(Buffer, (size_t)Size,
                 "mode=%u;max=%u;min=%u;last=%u;gap=%u;cot=%u;sens=%u\r\n",
                 (unsigned)Cfg->LedMode,
                 (unsigned)Cfg->BrightnessMax,
                 (unsigned)Cfg->BrightnessMin,
                 (unsigned)Cfg->FlashLastTime,
                 (unsigned)Cfg->FlashGapTime,
                 (unsigned)Cfg->FlashCountSet,
                 (unsigned)Cfg->MotionThr);
    if (n < 0) return 0U;
    if ((uint16_t)n >= Size) return 0U;   /* truncated */
    return (uint16_t)n;
}
