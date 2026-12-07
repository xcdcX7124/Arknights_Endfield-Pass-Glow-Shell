#include "stm32f10x.h"
#include "MPU6050.h"
#include "MPU6050_Reg.h"

#define MPU6050_ADDRESS                 0xD0U
#define MPU6050_WHO_AM_I_VALUE          0x68U

#define MPU6050_I2C_TIMEOUT             100000U
#define MPU6050_INIT_ATTEMPTS           3U
#define MPU6050_STARTUP_DELAY_MS        100U
#define MPU6050_RESET_DELAY_MS          100U
#define MPU6050_BUS_RECOVERY_CLOCKS     9U
#define MPU6050_SENSOR_DATA_LENGTH      14U

#define MPU6050_MOT_ENABLE              0x40U
#define MPU6050_MOT_COUNT_MASK          0x03U

#define MPU6050_SCL_PIN                 GPIO_Pin_10
#define MPU6050_SDA_PIN                 GPIO_Pin_11

#define MPU6050_DEMCR                   (*(volatile uint32_t *)0xE000EDFCUL)
#define MPU6050_DWT_CTRL                (*(volatile uint32_t *)0xE0001000UL)
#define MPU6050_DWT_CYCCNT              (*(volatile uint32_t *)0xE0001004UL)
#define MPU6050_DEMCR_TRCENA            (1UL << 24)
#define MPU6050_DWT_CTRL_CYCCNTENA      (1UL << 0)

static uint8_t MPU6050_Initialized = 0U;
static uint8_t MPU6050_CycleCounterInitialized = 0U;
static uint8_t MPU6050_MotionEnabled = 0U;
static uint8_t MPU6050_MotionThreshold = MPU6050_MOTION_THRESHOLD;

/**
  * @brief  Mask interrupts for the short STM32F1 I2C closing sequence.
  */
static uint32_t MPU6050_EnterCritical(void)
{
    uint32_t Primask;

    Primask = __get_PRIMASK();
    __disable_irq();
    return Primask;
}

/**
  * @brief  Restore the interrupt mask saved by MPU6050_EnterCritical().
  */
static void MPU6050_ExitCritical(uint32_t Primask)
{
    if (Primask == 0U)
    {
        __enable_irq();
    }
}

/**
  * @brief  Enable the Cortex-M3 cycle counter used for calibrated delays.
  */
static void MPU6050_DelayInit(void)
{
    if (MPU6050_CycleCounterInitialized == 0U)
    {
        MPU6050_DEMCR |= MPU6050_DEMCR_TRCENA;
        MPU6050_DWT_CYCCNT = 0U;
        MPU6050_DWT_CTRL |= MPU6050_DWT_CTRL_CYCCNTENA;
        MPU6050_CycleCounterInitialized = 1U;
    }
}

/**
  * @brief  Delay based on the Cortex-M3 core cycle counter.
  */
static void MPU6050_DelayUs(uint32_t Us)
{
    uint32_t Start;
    uint32_t Cycles;

    MPU6050_DelayInit();

    Start = MPU6050_DWT_CYCCNT;
    Cycles = (SystemCoreClock / 1000000U) * Us;
    while ((uint32_t)(MPU6050_DWT_CYCCNT - Start) < Cycles)
    {
        __NOP();
    }
}

/**
  * @brief  Millisecond delay used during device startup/reset.
  */
static void MPU6050_DelayMs(uint32_t Ms)
{
    while (Ms != 0U)
    {
        MPU6050_DelayUs(1000U);
        Ms--;
    }
}

/**
  * @brief  Check the STM32 I2C error flags.
  */
static uint8_t MPU6050_I2CError(void)
{
    if (I2C_GetFlagStatus(I2C2, I2C_FLAG_AF) == SET)
    {
        return 1;
    }
    if (I2C_GetFlagStatus(I2C2, I2C_FLAG_BERR) == SET)
    {
        return 1;
    }
    if (I2C_GetFlagStatus(I2C2, I2C_FLAG_ARLO) == SET)
    {
        return 1;
    }
    if (I2C_GetFlagStatus(I2C2, I2C_FLAG_OVR) == SET)
    {
        return 1;
    }

    return 0;
}

/**
  * @brief  Clear all I2C error flags used by this driver.
  */
static void MPU6050_ClearI2CErrorFlags(void)
{
    if (I2C_GetFlagStatus(I2C2, I2C_FLAG_AF) == SET)
    {
        I2C_ClearFlag(I2C2, I2C_FLAG_AF);
    }
    if (I2C_GetFlagStatus(I2C2, I2C_FLAG_BERR) == SET)
    {
        I2C_ClearFlag(I2C2, I2C_FLAG_BERR);
    }
    if (I2C_GetFlagStatus(I2C2, I2C_FLAG_ARLO) == SET)
    {
        I2C_ClearFlag(I2C2, I2C_FLAG_ARLO);
    }
    if (I2C_GetFlagStatus(I2C2, I2C_FLAG_OVR) == SET)
    {
        I2C_ClearFlag(I2C2, I2C_FLAG_OVR);
    }
}

/**
  * @brief  Terminate a failed transfer and clear its error flags.
  */
static void MPU6050_AbortTransfer(void)
{
    I2C_GenerateSTOP(I2C2, ENABLE);
    MPU6050_ClearI2CErrorFlags();
    I2C_AcknowledgeConfig(I2C2, ENABLE);
}

/**
  * @brief  Wait until the I2C bus is no longer busy.
  */
static uint8_t MPU6050_WaitBusFree(void)
{
    uint32_t Timeout = MPU6050_I2C_TIMEOUT;

    while (I2C_GetFlagStatus(I2C2, I2C_FLAG_BUSY) == SET)
    {
        if (MPU6050_I2CError() != 0U)
        {
            return 0;
        }
        if (Timeout == 0U)
        {
            return 0;
        }
        Timeout--;
    }

    return 1;
}

/**
  * @brief  Configure PB10/PB11 as I2C2 alternate-function open-drain pins.
  */
static void MPU6050_GPIO_AFInit(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    GPIO_SetBits(GPIOB, MPU6050_SCL_PIN | MPU6050_SDA_PIN);

    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_OD;
    GPIO_InitStructure.GPIO_Pin = MPU6050_SCL_PIN | MPU6050_SDA_PIN;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &GPIO_InitStructure);
}

/**
  * @brief  Configure PB10/PB11 as GPIO open-drain pins for bus recovery.
  */
static void MPU6050_GPIO_ODInit(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    GPIO_SetBits(GPIOB, MPU6050_SCL_PIN | MPU6050_SDA_PIN);

    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_OD;
    GPIO_InitStructure.GPIO_Pin = MPU6050_SCL_PIN | MPU6050_SDA_PIN;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &GPIO_InitStructure);

    GPIO_SetBits(GPIOB, MPU6050_SCL_PIN | MPU6050_SDA_PIN);
}

/**
  * @brief  Configure and enable I2C2 with the original project settings.
  */
static void MPU6050_I2C_PeripheralInit(void)
{
    I2C_InitTypeDef I2C_InitStructure;

    I2C_InitStructure.I2C_Mode = I2C_Mode_I2C;
    I2C_InitStructure.I2C_ClockSpeed = 50000;
    I2C_InitStructure.I2C_DutyCycle = I2C_DutyCycle_2;
    I2C_InitStructure.I2C_Ack = I2C_Ack_Enable;
    I2C_InitStructure.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_InitStructure.I2C_OwnAddress1 = 0x00;
    I2C_Init(I2C2, &I2C_InitStructure);

    I2C_Cmd(I2C2, ENABLE);
}

/**
  * @brief  Clock PB10/PB11 high for up to nine cycles and then issue STOP.
  * @retval 1 if both bus lines were released, otherwise 0.
  */
static uint8_t MPU6050_I2C_BusClear(void)
{
    uint8_t ClockCount;

    MPU6050_GPIO_ODInit();
    MPU6050_DelayUs(10U);

    if (GPIO_ReadInputDataBit(GPIOB, MPU6050_SDA_PIN) == Bit_RESET)
    {
        for (ClockCount = 0U; ClockCount < MPU6050_BUS_RECOVERY_CLOCKS; ClockCount++)
        {
            GPIO_ResetBits(GPIOB, MPU6050_SCL_PIN);
            MPU6050_DelayUs(5U);
            GPIO_SetBits(GPIOB, MPU6050_SCL_PIN);
            MPU6050_DelayUs(5U);

            if (GPIO_ReadInputDataBit(GPIOB, MPU6050_SDA_PIN) != Bit_RESET)
            {
                break;
            }
        }
    }

    /* Generate a STOP condition: SDA low while SCL high, then release SDA. */
    GPIO_ResetBits(GPIOB, MPU6050_SDA_PIN);
    MPU6050_DelayUs(5U);
    GPIO_SetBits(GPIOB, MPU6050_SCL_PIN);
    MPU6050_DelayUs(5U);
    GPIO_SetBits(GPIOB, MPU6050_SDA_PIN);
    MPU6050_DelayUs(10U);

    if ((GPIO_ReadInputDataBit(GPIOB, MPU6050_SCL_PIN) == Bit_RESET) ||
        (GPIO_ReadInputDataBit(GPIOB, MPU6050_SDA_PIN) == Bit_RESET))
    {
        return 0;
    }

    return 1;
}

/**
  * @brief  Recover the bus and reinitialize the STM32 I2C2 peripheral.
  */
static uint8_t MPU6050_I2C_Recover(void)
{
    uint8_t BusReady;

    I2C_Cmd(I2C2, DISABLE);
    BusReady = MPU6050_I2C_BusClear();

    I2C_DeInit(I2C2);
    MPU6050_GPIO_AFInit();
    MPU6050_I2C_PeripheralInit();

    return BusReady;
}

/**
  * @brief  Initialize clocks, GPIO, bus state and I2C2 at startup.
  */
static uint8_t MPU6050_I2C_HardwareInit(void)
{
    uint8_t BusReady;

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C2, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    BusReady = MPU6050_I2C_BusClear();
    I2C_DeInit(I2C2);
    MPU6050_GPIO_AFInit();
    MPU6050_I2C_PeripheralInit();

    return BusReady;
}

/**
  * @brief  Wait for an I2C event with a bounded polling timeout.
  */
static uint8_t MPU6050_WaitEvent(uint32_t Event)
{
    uint32_t Timeout = MPU6050_I2C_TIMEOUT;

    while (I2C_CheckEvent(I2C2, Event) != SUCCESS)
    {
        if (MPU6050_I2CError() != 0U)
        {
            return 0;
        }
        if (Timeout == 0U)
        {
            return 0;
        }
        Timeout--;
    }

    return (MPU6050_I2CError() == 0U) ? 1U : 0U;
}

/**
  * @brief  Wait for an I2C flag with a bounded polling timeout.
  */
static uint8_t MPU6050_WaitFlag(uint32_t Flag)
{
    uint32_t Timeout = MPU6050_I2C_TIMEOUT;

    while (I2C_GetFlagStatus(I2C2, Flag) == RESET)
    {
        if (MPU6050_I2CError() != 0U)
        {
            return 0;
        }
        if (Timeout == 0U)
        {
            return 0;
        }
        Timeout--;
    }

    return (MPU6050_I2CError() == 0U) ? 1U : 0U;
}

/**
  * @brief  Write one MPU6050 register.
  */
static uint8_t MPU6050_WriteRegInternal(uint8_t RegAddress, uint8_t Data)
{
    MPU6050_ClearI2CErrorFlags();
    if (MPU6050_WaitBusFree() == 0U)
    {
        return 0U;
    }

    I2C_GenerateSTART(I2C2, ENABLE);
    if (MPU6050_WaitEvent(I2C_EVENT_MASTER_MODE_SELECT) == 0U)
    {
        goto fail;
    }

    I2C_Send7bitAddress(I2C2, MPU6050_ADDRESS, I2C_Direction_Transmitter);

    if (MPU6050_WaitEvent(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED) == 0U)
    {
        goto fail;
    }

    I2C_SendData(I2C2, RegAddress);

    if (MPU6050_WaitEvent(I2C_EVENT_MASTER_BYTE_TRANSMITTING) == 0U)
    {
        goto fail;
    }

    I2C_SendData(I2C2, Data);

    if (MPU6050_WaitEvent(I2C_EVENT_MASTER_BYTE_TRANSMITTED) == 0U)
    {
        goto fail;
    }

    I2C_GenerateSTOP(I2C2, ENABLE);

    if (MPU6050_WaitBusFree() == 0U)
    {
        return 0;
    }

    return 1;

fail:
    MPU6050_AbortTransfer();
    return 0;
}

/**
  * @brief  Send the register address and address the device for reading.
  */
static uint8_t MPU6050_StartRead(uint8_t RegAddress)
{
    MPU6050_ClearI2CErrorFlags();
    if (MPU6050_WaitBusFree() == 0U)
    {
        return 0U;
    }

    I2C_GenerateSTART(I2C2, ENABLE);
    if (MPU6050_WaitEvent(I2C_EVENT_MASTER_MODE_SELECT) == 0U)
    {
        goto fail;
    }

    I2C_Send7bitAddress(I2C2, MPU6050_ADDRESS, I2C_Direction_Transmitter);
    if (MPU6050_WaitEvent(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED) == 0U)
    {
        goto fail;
    }

    I2C_SendData(I2C2, RegAddress);
    if (MPU6050_WaitEvent(I2C_EVENT_MASTER_BYTE_TRANSMITTED) == 0U)
    {
        goto fail;
    }

    I2C_GenerateSTART(I2C2, ENABLE);
    if (MPU6050_WaitEvent(I2C_EVENT_MASTER_MODE_SELECT) == 0U)
    {
        goto fail;
    }

    I2C_Send7bitAddress(I2C2, MPU6050_ADDRESS, I2C_Direction_Receiver);

    return 1U;

fail:
    MPU6050_AbortTransfer();
    return 0U;
}

/**
  * @brief  Read one MPU6050 register.
  */
static uint8_t MPU6050_ReadRegInternal(uint8_t RegAddress, uint8_t *Data)
{
    uint32_t Primask;

    if (Data == 0)
    {
        return 0U;
    }

    Primask = MPU6050_EnterCritical();
    if (MPU6050_StartRead(RegAddress) == 0U)
    {
        MPU6050_ExitCritical(Primask);
        return 0U;
    }

    if (MPU6050_WaitEvent(I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED) == 0U)
    {
        MPU6050_ExitCritical(Primask);
        MPU6050_AbortTransfer();
        return 0U;
    }

    I2C_AcknowledgeConfig(I2C2, DISABLE);
    I2C_GenerateSTOP(I2C2, ENABLE);
    MPU6050_ExitCritical(Primask);

    if (MPU6050_WaitFlag(I2C_FLAG_RXNE) == 0U)
    {
        goto fail;
    }

    *Data = I2C_ReceiveData(I2C2);
    I2C_AcknowledgeConfig(I2C2, ENABLE);

    if (MPU6050_WaitBusFree() == 0U)
    {
        return 0U;
    }

    return 1U;

fail:
    MPU6050_AbortTransfer();
    return 0U;
}

/**
  * @brief  Read the six sensor axes in one consecutive 14-byte transfer.
  */
static uint8_t MPU6050_ReadSensorData(uint8_t *Data)
{
    uint8_t WriteIndex;
    uint16_t Remaining;
    uint32_t Primask;

    if (Data == 0)
    {
        return 0U;
    }

    Primask = MPU6050_EnterCritical();
    if (MPU6050_StartRead(MPU6050_ACCEL_XOUT_H) == 0U)
    {
        MPU6050_ExitCritical(Primask);
        return 0U;
    }

    if (MPU6050_WaitEvent(I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED) == 0U)
    {
        MPU6050_ExitCritical(Primask);
        MPU6050_AbortTransfer();
        return 0U;
    }
    MPU6050_ExitCritical(Primask);

    WriteIndex = 0U;
    Remaining = MPU6050_SENSOR_DATA_LENGTH;

    while (Remaining > 3U)
    {
        if (MPU6050_WaitFlag(I2C_FLAG_RXNE) == 0U)
        {
            goto fail;
        }

        Data[WriteIndex] = I2C_ReceiveData(I2C2);
        WriteIndex++;
        Remaining--;
    }

    if (MPU6050_WaitFlag(I2C_FLAG_BTF) == 0U)
    {
        goto fail;
    }

    /*
     * STM32F1 errata: keep this short closing sequence interrupt-free.
     * For a 14-byte frame, WriteIndex is 11 at this point.
     */
    Primask = MPU6050_EnterCritical();
    I2C_AcknowledgeConfig(I2C2, DISABLE);
    Data[WriteIndex] = I2C_ReceiveData(I2C2);
    WriteIndex++;
    I2C_GenerateSTOP(I2C2, ENABLE);

    Data[WriteIndex] = I2C_ReceiveData(I2C2);
    WriteIndex++;
    MPU6050_ExitCritical(Primask);

    if (MPU6050_WaitFlag(I2C_FLAG_RXNE) == 0U)
    {
        goto fail;
    }

    Data[WriteIndex] = I2C_ReceiveData(I2C2);
    I2C_AcknowledgeConfig(I2C2, ENABLE);

    if (MPU6050_WaitBusFree() == 0U)
    {
        return 0U;
    }

    return 1U;

fail:
    MPU6050_AbortTransfer();
    return 0U;
}

/**
  * @brief  Apply the motion interrupt configuration and verify the registers.
  */
static uint8_t MPU6050_ApplyMotionConfig(void)
{
    uint8_t RegisterValue;

    /* Change sources while interrupts are disabled. */
    if (MPU6050_WriteRegInternal(MPU6050_INT_ENABLE, 0x00U) == 0U)
    {
        goto fail;
    }

    /* The motion detector uses the accelerometer DHPF path. */
    if (MPU6050_WriteRegInternal(MPU6050_ACCEL_CONFIG,
                                 MPU6050_MOTION_ACCEL_CONFIG) == 0U)
    {
        goto fail;
    }
    if (MPU6050_WriteRegInternal(MPU6050_MOT_THR,
                                 MPU6050_MotionThreshold) == 0U)
    {
        goto fail;
    }
    if (MPU6050_WriteRegInternal(MPU6050_MOT_DUR,
                                 MPU6050_MOTION_DURATION_MS) == 0U)
    {
        goto fail;
    }
    if (MPU6050_WriteRegInternal(MPU6050_MOT_DETECT_CTRL,
                                 (uint8_t)(MPU6050_MOTION_COUNT_DECREMENT &
                                           MPU6050_MOT_COUNT_MASK)) == 0U)
    {
        goto fail;
    }

    /* Reading INT_STATUS clears any event latched before this configuration. */
    if (MPU6050_ReadRegInternal(MPU6050_INT_STATUS, &RegisterValue) == 0U)
    {
        goto fail;
    }

    /* Active-high push-pull, 50 us pulse; INT_STATUS read clears the source. */
    if (MPU6050_WriteRegInternal(MPU6050_INT_PIN_CFG, 0x00U) == 0U)
    {
        goto fail;
    }

    if (MPU6050_ReadRegInternal(MPU6050_ACCEL_CONFIG, &RegisterValue) == 0U)
    {
        goto fail;
    }
    if (RegisterValue != (uint8_t)MPU6050_MOTION_ACCEL_CONFIG)
    {
        goto fail;
    }
    if (MPU6050_ReadRegInternal(MPU6050_MOT_THR, &RegisterValue) == 0U)
    {
        goto fail;
    }
    if (RegisterValue != MPU6050_MotionThreshold)
    {
        goto fail;
    }
    if (MPU6050_ReadRegInternal(MPU6050_MOT_DUR, &RegisterValue) == 0U)
    {
        goto fail;
    }
    if (RegisterValue != (uint8_t)MPU6050_MOTION_DURATION_MS)
    {
        goto fail;
    }
    if (MPU6050_ReadRegInternal(MPU6050_MOT_DETECT_CTRL,
                                &RegisterValue) == 0U)
    {
        goto fail;
    }
    if ((RegisterValue & MPU6050_MOT_COUNT_MASK) !=
        (uint8_t)(MPU6050_MOTION_COUNT_DECREMENT & MPU6050_MOT_COUNT_MASK))
    {
        goto fail;
    }
    if (MPU6050_ReadRegInternal(MPU6050_INT_PIN_CFG, &RegisterValue) == 0U)
    {
        goto fail;
    }
    if (RegisterValue != 0x00U)
    {
        goto fail;
    }

    /* Enable only the motion-detection interrupt. */
    if (MPU6050_WriteRegInternal(MPU6050_INT_ENABLE,
                                 MPU6050_MOT_ENABLE) == 0U)
    {
        goto fail;
    }
    if (MPU6050_ReadRegInternal(MPU6050_INT_ENABLE, &RegisterValue) == 0U)
    {
        goto fail;
    }
    if (RegisterValue != MPU6050_MOT_ENABLE)
    {
        goto fail;
    }

    return 1U;

fail:
    (void)MPU6050_WriteRegInternal(MPU6050_INT_ENABLE, 0x00U);
    return 0U;
}

/**
  * @brief  Reset and configure the MPU6050, then verify WHO_AM_I.
  */
static uint8_t MPU6050_ResetAndConfigure(void)
{
    uint8_t RegisterValue;

    /* Device reset; DEVICE_RESET clears automatically when complete. */
    if (MPU6050_WriteRegInternal(MPU6050_PWR_MGMT_1, 0x80U) == 0U)
    {
        return 0;
    }

    /* The datasheet specifies up to 100 ms for register access after startup. */
    MPU6050_DelayMs(MPU6050_RESET_DELAY_MS);

    if (MPU6050_ReadRegInternal(MPU6050_PWR_MGMT_1, &RegisterValue) == 0U)
    {
        return 0;
    }

    if ((RegisterValue & 0x80U) != 0U)
    {
        return 0;
    }

    /* The datasheet reset value of WHO_AM_I is 0x68. */
    if (MPU6050_ReadRegInternal(MPU6050_WHO_AM_I, &RegisterValue) == 0U)
    {
        return 0;
    }

    if (RegisterValue != MPU6050_WHO_AM_I_VALUE)
    {
        return 0;
    }

    /*
     * Motion detection only uses the accelerometer DHPF path. Keep all
     * accelerometer axes active, disable the temperature sensor, and put all
     * three gyroscope axes into standby. With the gyroscopes disabled, the
     * register map directs the clock source to the internal 8 MHz oscillator.
     */
    if (MPU6050_WriteRegInternal(MPU6050_PWR_MGMT_1,
                                 MPU6050_PWR_MGMT_1_ACCEL_ONLY) == 0U)
    {
        return 0;
    }
    if (MPU6050_ReadRegInternal(MPU6050_PWR_MGMT_1, &RegisterValue) == 0U)
    {
        return 0;
    }
    if (RegisterValue != (uint8_t)MPU6050_PWR_MGMT_1_ACCEL_ONLY)
    {
        return 0;
    }

    if (MPU6050_WriteRegInternal(MPU6050_PWR_MGMT_2,
                                 MPU6050_PWR_MGMT_2_ACCEL_ONLY) == 0U)
    {
        return 0;
    }
    if (MPU6050_ReadRegInternal(MPU6050_PWR_MGMT_2, &RegisterValue) == 0U)
    {
        return 0;
    }
    if (RegisterValue != (uint8_t)MPU6050_PWR_MGMT_2_ACCEL_ONLY)
    {
        return 0;
    }
    if (MPU6050_WriteRegInternal(MPU6050_SMPLRT_DIV, 0x09U) == 0U)
    {
        return 0;
    }
    if (MPU6050_WriteRegInternal(MPU6050_CONFIG, 0x06U) == 0U)
    {
        return 0;
    }
    if (MPU6050_WriteRegInternal(MPU6050_GYRO_CONFIG, 0x18U) == 0U)
    {
        return 0;
    }
    if (MPU6050_WriteRegInternal(MPU6050_ACCEL_CONFIG, 0x18U) == 0U)
    {
        return 0;
    }

    /* A reset clears all interrupt registers, so restore an active configuration. */
    if ((MPU6050_MotionEnabled != 0U) &&
        (MPU6050_ApplyMotionConfig() == 0U))
    {
        return 0;
    }

    return 1;
}

/**
  * @brief  Initialize the MPU6050 and recover it automatically if needed.
  */
void MPU6050_Init(void)
{
    uint8_t Attempt;
    uint8_t BusReady;

    MPU6050_Initialized = 0;

    BusReady = MPU6050_I2C_HardwareInit();

    /* Wait for the maximum datasheet start-up time before register access. */
    MPU6050_DelayMs(MPU6050_STARTUP_DELAY_MS);

    for (Attempt = 0U; Attempt < MPU6050_INIT_ATTEMPTS; Attempt++)
    {
        if ((BusReady == 0U) && (Attempt == 0U))
        {
            BusReady = MPU6050_I2C_Recover();
        }
        else if (Attempt != 0U)
        {
            BusReady = MPU6050_I2C_Recover();
        }

        if (BusReady == 0U)
        {
            continue;
        }

        if (MPU6050_ResetAndConfigure() != 0U)
        {
            MPU6050_Initialized = 1;
            return;
        }
    }
}

/**
  * @brief  Write one MPU6050 register through the public driver API.
  */
void MPU6050_WriteReg(uint8_t RegAddress, uint8_t Data)
{
    (void)MPU6050_WriteRegInternal(RegAddress, Data);
}

/**
  * @brief  Read one MPU6050 register through the public driver API.
  */
uint8_t MPU6050_ReadReg(uint8_t RegAddress)
{
    uint8_t Data = 0xFF;

    (void)MPU6050_ReadRegInternal(RegAddress, &Data);
    return Data;
}

/**
  * @brief  Write one register and return 1 only when the transfer succeeded.
  */
uint8_t MPU6050_WriteRegChecked(uint8_t RegAddress, uint8_t Data)
{
    if (MPU6050_Initialized == 0U)
    {
        return 0U;
    }

    return MPU6050_WriteRegInternal(RegAddress, Data);
}

/**
  * @brief  Read one register and return 1 only when the transfer succeeded.
  */
uint8_t MPU6050_ReadRegChecked(uint8_t RegAddress, uint8_t *Data)
{
    if ((MPU6050_Initialized == 0U) || (Data == 0))
    {
        return 0U;
    }

    return MPU6050_ReadRegInternal(RegAddress, Data);
}

/**
  * @brief  Set the raw motion-detection threshold (MOT_THR, 1 LSB = 1 mg).
  * @param  Threshold Raw 8-bit MOT_THR value.
  * @retval 1 on success, 0 on communication/verification failure.
  * @note   Call with the shared I2C mutex held. The threshold is stored only
  *         after the register write has been verified by a read-back.
  */
uint8_t MPU6050_SetMotionThreshold(uint8_t Threshold)
{
    uint8_t RegisterValue;

    if (MPU6050_Initialized == 0U)
    {
        return 0U;
    }

    if (MPU6050_WriteRegInternal(MPU6050_MOT_THR, Threshold) == 0U)
    {
        return 0U;
    }
    if (MPU6050_ReadRegInternal(MPU6050_MOT_THR, &RegisterValue) == 0U)
    {
        return 0U;
    }
    if (RegisterValue != Threshold)
    {
        return 0U;
    }

    MPU6050_MotionThreshold = Threshold;
    return 1U;
}

/**
  * @brief  Enable the MPU6050 motion interrupt using the current settings.
  * @retval 1 on success, 0 if the device is not initialized or verification fails.
  */
uint8_t MPU6050_MotionInit(void)
{
    if (MPU6050_Initialized == 0U)
    {
        return 0U;
    }

    MPU6050_MotionEnabled = 0U;
    if (MPU6050_ApplyMotionConfig() == 0U)
    {
        return 0U;
    }

    MPU6050_MotionEnabled = 1U;
    return 1U;
}

/**
  * @brief  Return the MPU6050 WHO_AM_I value, or 0xFF on communication failure.
  */
uint8_t MPU6050_GetID(void)
{
    uint8_t ID = 0xFF;

    (void)MPU6050_ReadRegInternal(MPU6050_WHO_AM_I, &ID);
    return ID;
}

/**
  * @brief  Read all six axes in one consecutive 14-byte transfer.
  */
void MPU6050_GetData(int16_t *AccX, int16_t *AccY, int16_t *AccZ,
                     int16_t *GyroX, int16_t *GyroY, int16_t *GyroZ)
{
    uint8_t Data[MPU6050_SENSOR_DATA_LENGTH];
    int16_t AccXValue;
    int16_t AccYValue;
    int16_t AccZValue;
    int16_t GyroXValue;
    int16_t GyroYValue;
    int16_t GyroZValue;

    if ((AccX == 0) || (AccY == 0) || (AccZ == 0) ||
        (GyroX == 0) || (GyroY == 0) || (GyroZ == 0))
    {
        return;
    }

    if (MPU6050_Initialized == 0U)
    {
        if (MPU6050_I2C_Recover() == 0U)
        {
            return;
        }
        if (MPU6050_ResetAndConfigure() == 0U)
        {
            return;
        }
        MPU6050_Initialized = 1;
    }

    if (MPU6050_ReadSensorData(Data) == 0U)
    {
        MPU6050_Initialized = 0;

        if (MPU6050_I2C_Recover() == 0U)
        {
            return;
        }
        if (MPU6050_ResetAndConfigure() == 0U)
        {
            return;
        }

        MPU6050_Initialized = 1;

        if (MPU6050_ReadSensorData(Data) == 0U)
        {
            MPU6050_Initialized = 0;
            return;
        }
    }

    AccXValue = (int16_t)(((uint16_t)Data[0] << 8) | Data[1]);
    AccYValue = (int16_t)(((uint16_t)Data[2] << 8) | Data[3]);
    AccZValue = (int16_t)(((uint16_t)Data[4] << 8) | Data[5]);
    GyroXValue = (int16_t)(((uint16_t)Data[8] << 8) | Data[9]);
    GyroYValue = (int16_t)(((uint16_t)Data[10] << 8) | Data[11]);
    GyroZValue = (int16_t)(((uint16_t)Data[12] << 8) | Data[13]);

    *AccX = AccXValue;
    *AccY = AccYValue;
    *AccZ = AccZValue;
    *GyroX = GyroXValue;
    *GyroY = GyroYValue;
    *GyroZ = GyroZValue;
}


