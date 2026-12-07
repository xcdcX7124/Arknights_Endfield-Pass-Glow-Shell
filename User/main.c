#include "stm32f10x.h"                  // Device header
#include "FreeRTOS.h"
#include "Task.h"
#include "semphr.h"
#include "String.h"
#include "stdlib.h"

#include "MPU6050.h"
#include "MPU6050_Reg.h"
#include "LED.h"
#include "MPU6050_INT.h"
#include "BT311.h"
#include "ConfigStore.h"

int16_t AX, AY, AZ, GX, GY, GZ;			//定义用于存放各个数据的变量
volatile uint8_t LED_Status=0;
volatile uint16_t LED_TotalFlashCounter=0;
volatile char LED_TotalFlashCounter_char[6];
volatile uint8_t LED_FlashCount=0;
volatile uint8_t LED_FlashCountSet=3;
volatile uint8_t LED_Notice=0;
volatile uint8_t LED_Mode=0;  //模式0为运动检测闪烁，模式1为持续闪烁，模式二为常亮
volatile uint8_t LED_BrightnessMax=50;
volatile uint8_t LED_BrightnessMin=0;
volatile uint8_t LED_FlashLastTime=10;
volatile uint8_t LED_FlashGapTime=0;
volatile uint16_t FlashTime=0;
volatile uint16_t GapTime=0;
volatile uint16_t EXTICounter=0;
volatile uint8_t MPU6050_MotionInitStatus=0;
volatile uint8_t MPU6050_LastInterruptStatus=0;
volatile uint8_t Bluetooth_Power=0;
volatile uint8_t Bluetooth_PowerRetry=0;
volatile uint8_t Bluetooth_WakeBusy=0;
volatile uint8_t MPU6050_IntSensitive = MPU6050_MOTION_THRESHOLD;


/* 蓝牙按键长按检测参数 */
#define BT_DEBOUNCE_MS   50U
#define BT_LONG_PRESS_MS 1000U
#define BT_REARM_MS      300U
#define CFG_SAVE_DELAY_MS 3000U

typedef enum
{
	BT_SCAN_ARMED = 0,	/* 空闲，等待按键按下 */
	BT_SCAN_MAYBE,		/* 消抖确认中 */
	BT_SCAN_CONFIRM,	/* 长按计时中 */
	BT_SCAN_IGNORE,		/* 已触发长按，忽略本次按压直到松开 */
	BT_SCAN_REARM		/* 松开后等待，防止抖动再次触发 */
} BT_ScanState_t;

static BT_ScanState_t BT_ScanState = BT_SCAN_ARMED;
static TickType_t BT_ScanStartTick = 0;
static void LED_EnterStopMode(void);


TaskHandle_t MPU6050_MotionTaskHandler=NULL;
TaskHandle_t LED_Ctrl_Mode0TaskHandler=NULL;
TaskHandle_t LED_Ctrl_Mode1TaskHandler=NULL;
TaskHandle_t LED_Ctrl_Mode2TaskHandler=NULL;
TaskHandle_t LED_PC13TaskHandler=NULL;
TaskHandle_t Bluetooth_TaskHandler=NULL;
TaskHandle_t Bluetooth_WakeupTaskHandler=NULL;
TaskHandle_t Bluetooth_PowerOnTaskHandler=NULL;
TaskHandle_t Bluetooth_ModeSwitchTaskHandler=NULL;


SemaphoreHandle_t xI2CMutex=NULL;

void EXTI9_5_IRQHandler(void)
{
	BaseType_t HigherPriorityTaskWoken=pdFALSE;

	if (EXTI_GetITStatus(EXTI_Line9) != RESET)
	{
		EXTI_ClearITPendingBit(EXTI_Line9);
		EXTICounter++;

		if (MPU6050_MotionTaskHandler != NULL)
		{
			vTaskNotifyGiveFromISR(MPU6050_MotionTaskHandler,
								   &HigherPriorityTaskWoken);
			portYIELD_FROM_ISR(HigherPriorityTaskWoken);
		}
	}
}

void MPU6050_MotionTask(void *arg)
{
	
	uint8_t InterruptStatus;
	uint8_t MotionDetected=0;

	(void)arg;

	if ((xI2CMutex != NULL) &&
		(xSemaphoreTake(xI2CMutex, portMAX_DELAY) == pdTRUE))
	{
		MPU6050_MotionInitStatus=MPU6050_MotionInit();
		if(MPU6050_MotionInitStatus==1U){
			(void)MPU6050_SetMotionThreshold(MPU6050_IntSensitive);
		}
		xSemaphoreGive(xI2CMutex);
	}

	while(1){
		MotionDetected=0;
		(void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

		if(MPU6050_MotionInitStatus==0U){
			continue;
		}

		if(xSemaphoreTake(xI2CMutex,portMAX_DELAY)==pdTRUE){
			if(MPU6050_ReadRegChecked(MPU6050_INT_STATUS,
									  &InterruptStatus)!=0U){
				MPU6050_LastInterruptStatus=InterruptStatus;
				if((InterruptStatus & MPU6050_MOTION_INT_STATUS_BIT)!=0U){
					LED_Status=1;
					LED_FlashCount=0;
					MotionDetected=1;
				}
			}
			xSemaphoreGive(xI2CMutex);
		}

		if((MotionDetected!=0U) && (LED_Ctrl_Mode0TaskHandler!=NULL)){
			(void)xTaskNotifyGive(LED_Ctrl_Mode0TaskHandler);
		}
	}
}

uint8_t BT_ScanButton(void)
{
	uint8_t Triggered = 0;
	TickType_t Now = xTaskGetTickCount();

	switch (BT_ScanState)
	{
		case BT_SCAN_ARMED:
			if (GPIO_ReadInputDataBit(GPIOB, GPIO_Pin_9) == Bit_SET)
			{
				BT_ScanState = BT_SCAN_MAYBE;
				BT_ScanStartTick = Now;
			}
			break;

		case BT_SCAN_MAYBE:
			if (GPIO_ReadInputDataBit(GPIOB, GPIO_Pin_9) == Bit_SET)
			{
				if ((Now - BT_ScanStartTick) >= pdMS_TO_TICKS(BT_DEBOUNCE_MS))
				{
					BT_ScanState = BT_SCAN_CONFIRM;
					BT_ScanStartTick = Now;
				}
			}
			else
			{
				BT_ScanState = BT_SCAN_ARMED;
			}
			break;

		case BT_SCAN_CONFIRM:
			if (GPIO_ReadInputDataBit(GPIOB, GPIO_Pin_9) == Bit_SET)
			{
				if ((Now - BT_ScanStartTick) >= pdMS_TO_TICKS(BT_LONG_PRESS_MS))
				{
					Triggered = 1;
					BT_ScanState = BT_SCAN_IGNORE;
				}
			}
			else
			{
				BT_ScanState = BT_SCAN_REARM;
				BT_ScanStartTick = Now;
			}
			break;

		case BT_SCAN_IGNORE:
			if (GPIO_ReadInputDataBit(GPIOB, GPIO_Pin_9) == Bit_RESET)
			{
				BT_ScanState = BT_SCAN_REARM;
				BT_ScanStartTick = Now;
			}
			break;

		case BT_SCAN_REARM:
			if ((Now - BT_ScanStartTick) >= pdMS_TO_TICKS(BT_REARM_MS))
			{
				BT_ScanState = BT_SCAN_ARMED;
			}
			else if (GPIO_ReadInputDataBit(GPIOB, GPIO_Pin_9) == Bit_SET)
			{
				/* 释放后在防重入等待期间再按下，回到忽略状态，必须重新完整松开 */
				BT_ScanState = BT_SCAN_IGNORE;
			}
			break;
	}

	return Triggered;
}

static void ConfigStore_BuildCurrent(ConfigData_t *Cfg)
{
	if(Cfg == NULL)return;
	Cfg->LedMode = LED_Mode;
	Cfg->BrightnessMax = LED_BrightnessMax;
	Cfg->BrightnessMin = LED_BrightnessMin;
	Cfg->FlashLastTime = LED_FlashLastTime;
	Cfg->FlashGapTime = LED_FlashGapTime;
	Cfg->FlashCountSet = LED_FlashCountSet;
	Cfg->MotionThr = MPU6050_IntSensitive;
	Cfg->Reserved = 0U;
}

void Bluetooth_Transmit(void *arg){
	
		while(1){
			
			{
				TickType_t WaitTicks = ConfigStore_IsPending() ?
					pdMS_TO_TICKS(CFG_SAVE_DELAY_MS) : portMAX_DELAY;
				if (ulTaskNotifyTake(pdTRUE, WaitTicks) == 0U){
					(void)ConfigStore_FlushPending();
					continue;
				}
			}
			
			
				if (BlueSerial_RxFlag == 1){
				
				snprintf((char*)LED_TotalFlashCounter_char,sizeof(LED_TotalFlashCounter_char),"%d",LED_TotalFlashCounter);
				Bluetooth_SendString((char*)LED_TotalFlashCounter_char);
		
				char *Tag = strtok(BlueSerial_RxPacket,",");  //提取第一个数据作为Tag
		
				if (strcmp(Tag, "key") == 0 ){  //Tag如果为key，则为收到按键数据包
			
					char *Action1 = strtok(NULL, ",");				//提取数据2，定义为按键动作1
					char *Action2 = strtok(NULL, ",");			//提取数据3，定义为按键动作2
			
					if(strcmp(Action1, "mode") == 0){
						
						LED_Mode++;
						if(LED_Mode>=3)LED_Mode=0;
						
						(void)xTaskNotifyGive(Bluetooth_ModeSwitchTaskHandler);
						}
					}
				else if (strcmp(Tag, "slider") == 0 ){
						char *Name = strtok(NULL, ",");				//提取数据2，定义为滑杆名称
						char *Value = strtok(NULL, ",");			//提取数据3，定义为滑杆值
				
				/*执行滑杆操作*/
					if (strcmp(Name, "max") == 0)			//最大亮度
					{
						if(atof(Value)>=0 && atof(Value)<=100)LED_BrightnessMax = atof(Value);
						if(LED_BrightnessMax < LED_BrightnessMin)LED_BrightnessMax=LED_BrightnessMin+1;
					}
					if (strcmp(Name, "min") == 0)			//最小亮度
					{
						if(atof(Value)>=0 && atof(Value)<=100)LED_BrightnessMin = atof(Value);
						if(LED_BrightnessMin > LED_BrightnessMax)LED_BrightnessMin=LED_BrightnessMax-1;
					}
					if (strcmp(Name, "last") == 0)			//闪烁持续时间（单位0.1s）
					{
						LED_FlashLastTime = atof(Value);
					}
					if (strcmp(Name, "gap") == 0)			//闪烁间隔（单位0.1s）
					{
						LED_FlashGapTime = atof(Value);
					}
					if (strcmp(Name, "cot") == 0)			//闪烁次数
					{
						if(atof(Value)>=0)LED_FlashCountSet = atof(Value);
					}
					if (strcmp(Name, "sens") == 0)			//MPU6050灵敏度
					{
						if(Value != NULL){
							char *End = NULL;
							long SensRaw = strtol(Value, &End, 10);
							if((End != Value) && (*End == '\0') && (SensRaw >= 0L) && (SensRaw <= 255L)){
								if((xI2CMutex != NULL) &&
								   (xSemaphoreTake(xI2CMutex, portMAX_DELAY) == pdTRUE)){
									if(MPU6050_SetMotionThreshold((uint8_t)SensRaw)!=0U){
										MPU6050_IntSensitive = (uint8_t)SensRaw;
									}
									xSemaphoreGive(xI2CMutex);
								}
							}
						}
					}
				
				}
				FlashTime=(LED_FlashLastTime*100)/(LED_BrightnessMax-LED_BrightnessMin);
				GapTime=(LED_FlashGapTime*100);
				{
					ConfigData_t Cfg;
					ConfigStore_BuildCurrent(&Cfg);
					ConfigStore_RequestSave(&Cfg);

					(void)xTaskNotifyGive(LED_PC13TaskHandler);//收到数据后闪烁两次PC13提示
					
					char Buffer[70];
					if(ConfigStore_Serialize(&Cfg,Buffer,sizeof(Buffer))!=0U){
						Bluetooth_SendString(Buffer);
					}
				}
				
				BlueSerial_RxFlag = 0;  //处理完成后标志位置0允许处理下一个数据包
				}
				
			}
		
}

void Bluetooth_WakeupTask(void *arg){

	(void)arg;

	while(1){
		(void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

		/* 丢弃积压的通知，避免同一组闪烁周期把长按事件重复送到本任务 */
		while (ulTaskNotifyTake(pdTRUE, 0) != 0U)
		{
		}

		if (Bluetooth_Power == 0)
		{
			/* 模块处于休眠：RST 拉低 3s 后释放完成唤醒 */
			Bluetooth_WakeBusy = 1;
			RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1,ENABLE);
			GPIO_WriteBit(GPIOB, GPIO_Pin_8, Bit_RESET);
			vTaskDelay(pdMS_TO_TICKS(3000));
			GPIO_WriteBit(GPIOB, GPIO_Pin_8, Bit_SET);
			Bluetooth_Power = 1;
			Bluetooth_WakeBusy = 0;
		}
		else
		{
			uint16_t SleepWait = 0;

			Bluetooth_OK = 0;

			Bluetooth_ATcmd(Bluetooth_Sleep);

			while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET)
			{
			}

			while ((Bluetooth_OK == 0U) && (SleepWait < 50U))
			{
				vTaskDelay(pdMS_TO_TICKS(10));
				SleepWait++;
			}

			(void)ConfigStore_FlushPending();

			Bluetooth_Power = 0;
			RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1,DISABLE);
		}
	}
}

void Bluetooth_PowerOnTask(void *arg){
	while(1){
			vTaskDelay(pdMS_TO_TICKS(2000));
			Bluetooth_ATcmd(Bluetooth_Sleep);
			vTaskDelay(pdMS_TO_TICKS(200));
			if(Bluetooth_OK==0){
					Bluetooth_PowerRetry++;
				}
			if(Bluetooth_OK>=1){
				Bluetooth_OK=0;
				xTaskCreate(Bluetooth_WakeupTask,"Bluetooth_WakeupTask",512,NULL,2,&Bluetooth_WakeupTaskHandler);
				RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1,DISABLE);
				vTaskDelete(Bluetooth_PowerOnTaskHandler);
			}
			else if(Bluetooth_PowerRetry>=10){
				Bluetooth_Power=1;
				xTaskCreate(Bluetooth_WakeupTask,"Bluetooth_WakeupTask",512,NULL,2,&Bluetooth_WakeupTaskHandler);
				vTaskDelete(Bluetooth_PowerOnTaskHandler);
			
			}
		}
		
}

void LED_Ctrl_Mode0(void *arg){
	uint8_t AnimationFinished;

	(void)arg;
	
	while(1){
		
		(void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

		if(LED_Status==0U){
			continue;
		}

		while(LED_Status!=0U){	
			if(LED_Mode==0){
				RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
				RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3,ENABLE);
				TIM_Cmd(TIM3,ENABLE);
				for (Brightness = LED_BrightnessMin; Brightness <= LED_BrightnessMax; Brightness++)
				{	
					if(LED_Notice>=1){  //判断有没有闪灯任务，有则优先闪灯提示
						LED_Notice--;
						PWM_SetCompare(LED_BrightnessMax);
						vTaskDelay(pdMS_TO_TICKS(250));
						PWM_SetCompare(0);
						vTaskDelay(pdMS_TO_TICKS(250));
					}
					
					if(BT_ScanButton()!=0U){  //扫描长按，确认后切换蓝牙开关
						LED_Notice=2;			//长按成功，闪烁提示反馈
						if(Bluetooth_WakeupTaskHandler!=NULL){
							(void)xTaskNotifyGive(Bluetooth_WakeupTaskHandler);
						}
					}
					
					PWM_SetCompare(Brightness);
					
					vTaskDelay(pdMS_TO_TICKS(FlashTime));
					
				}
				for (Brightness = LED_BrightnessMin; Brightness <= LED_BrightnessMax; Brightness++)
				{
					
					if(LED_Notice>=1){  
						LED_Notice--;
						PWM_SetCompare(LED_BrightnessMax);
						vTaskDelay(pdMS_TO_TICKS(250));
						PWM_SetCompare(0);
						vTaskDelay(pdMS_TO_TICKS(250));
					}
					
					if(BT_ScanButton()!=0U){  //扫描长按，确认后切换蓝牙开关
						LED_Notice=2;			//长按成功，闪烁提示反馈
						if(Bluetooth_WakeupTaskHandler!=NULL){
							(void)xTaskNotifyGive(Bluetooth_WakeupTaskHandler);
						}
					}
					PWM_SetCompare(LED_BrightnessMax - Brightness);
					vTaskDelay(pdMS_TO_TICKS(FlashTime));
				}
				LED_FlashCount++;
				LED_TotalFlashCounter++;
				if(Bluetooth_Power==1){
					snprintf((char*)LED_TotalFlashCounter_char,sizeof(LED_TotalFlashCounter_char),"%d",LED_TotalFlashCounter);
					Bluetooth_SendString((char*)LED_TotalFlashCounter_char);
				}
				vTaskDelay(pdMS_TO_TICKS(GapTime));


				AnimationFinished=0;
				taskENTER_CRITICAL();
				if(LED_FlashCount>=LED_FlashCountSet){
					LED_Status=0U;
					AnimationFinished=1;
				}
				taskEXIT_CRITICAL();

				if(AnimationFinished!=0U){
					PWM_SetCompare(0);
					
					TIM_Cmd(TIM3,DISABLE);
					RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3,DISABLE);
					RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, DISABLE);
					if((LED_Mode == 0U) && (Bluetooth_Power == 0U) && (Bluetooth_WakeBusy == 0U)){
						LED_EnterStopMode();
					}
				}
			}
		}
	}
}
static void LED_EnterStopMode(void){
	uint8_t IntStatus = 0U;

	/* 模式0动画已结束，PWM保持熄灭 */
	PWM_SetCompare(0);

	/* 进入STOP前把延迟保存的配置落盘，避免断电丢失 */
	(void)ConfigStore_FlushPending();

	RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR, ENABLE);

	/* 读取并清除MPU6050运动中断状态，确保STOP期间INT为低电平，
	   下一次运动才能产生新的上升沿来唤醒MCU */
	if ((xI2CMutex != NULL) &&
		(xSemaphoreTake(xI2CMutex, portMAX_DELAY) == pdTRUE)){
		(void)MPU6050_ReadRegChecked(MPU6050_INT_STATUS, &IntStatus);
		xSemaphoreGive(xI2CMutex);
	}

	/* 清掉EXTI9的pending，避免进入STOP后被残留中断立即唤醒 */
	EXTI_ClearITPendingBit(EXTI_Line9);

	/* 挂起调度器后进入STOP，由MPU6050运动中断(PA9/EXTI9)唤醒 */
	vTaskSuspendAll();
	PWR_EnterSTOPMode(PWR_Regulator_LowPower, PWR_STOPEntry_WFI);

	/* STOP唤醒后HSE/PLL已停止，重新配置回72MHz系统时钟 */
	SystemInit();

	xTaskResumeAll();
}
void LED_Ctrl_Mode1(void *arg){
	while(1){
			RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
			RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3,ENABLE);
			TIM_Cmd(TIM3,ENABLE);
		
			for (Brightness = LED_BrightnessMin; Brightness <= LED_BrightnessMax; Brightness++)
				{	
					if(LED_Notice>=1){  //判断有没有闪灯任务，有则优先闪灯提示
						LED_Notice--;
						PWM_SetCompare(LED_BrightnessMax);
						vTaskDelay(pdMS_TO_TICKS(250));
						PWM_SetCompare(0);
						vTaskDelay(pdMS_TO_TICKS(250));
					}
					
					if(BT_ScanButton()!=0U){  //扫描长按，确认后切换蓝牙开关
						LED_Notice=2;			//长按成功，闪烁提示反馈
						if(Bluetooth_WakeupTaskHandler!=NULL){
							(void)xTaskNotifyGive(Bluetooth_WakeupTaskHandler);
						}
					}
					
					PWM_SetCompare(Brightness);
					
					vTaskDelay(pdMS_TO_TICKS(FlashTime));
					
				}
				for (Brightness = LED_BrightnessMin; Brightness <= LED_BrightnessMax; Brightness++)
				{
					
					if(LED_Notice>=1){  
						LED_Notice--;
						PWM_SetCompare(LED_BrightnessMax);
						vTaskDelay(pdMS_TO_TICKS(250));
						PWM_SetCompare(0);
						vTaskDelay(pdMS_TO_TICKS(250));
					}
					
					if(BT_ScanButton()!=0U){  //扫描长按，确认后切换蓝牙开关
						LED_Notice=2;			//长按成功，闪烁提示反馈
						if(Bluetooth_WakeupTaskHandler!=NULL){
							(void)xTaskNotifyGive(Bluetooth_WakeupTaskHandler);
						}
					}
					PWM_SetCompare(LED_BrightnessMax - Brightness);
					vTaskDelay(pdMS_TO_TICKS(FlashTime));
				}
				vTaskDelay(pdMS_TO_TICKS(GapTime));
	}
}

void LED_Ctrl_Mode2(void *arg){
	while(1){
		RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
			RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3,ENABLE);
			TIM_Cmd(TIM3,ENABLE);
			
					if(LED_Notice>=1){  //判断有没有闪灯任务，有则优先闪灯提示
						PWM_SetCompare(0);
						LED_Notice--;
						PWM_SetCompare(LED_BrightnessMax);
						vTaskDelay(pdMS_TO_TICKS(250));
						PWM_SetCompare(0);
						vTaskDelay(pdMS_TO_TICKS(250));
					}
					
					if(BT_ScanButton()!=0U){  //扫描长按，确认后切换蓝牙开关
						LED_Notice=2;			//长按成功，闪烁提示反馈
						if(Bluetooth_WakeupTaskHandler!=NULL){
							(void)xTaskNotifyGive(Bluetooth_WakeupTaskHandler);
						}
					}
					
				PWM_SetCompare(LED_BrightnessMax);
				vTaskDelay(10);
	}
}

void Bluetooth_ModeSwitchTask(void *arg){
	while(1){
		(void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
		
		switch(LED_Mode){
			case 0:
				if(LED_Ctrl_Mode1TaskHandler!=NULL){
					vTaskDelete(LED_Ctrl_Mode1TaskHandler);
					LED_Ctrl_Mode1TaskHandler=NULL;
				}
				if(LED_Ctrl_Mode2TaskHandler!=NULL){
					vTaskDelete(LED_Ctrl_Mode2TaskHandler);
					LED_Ctrl_Mode2TaskHandler=NULL;
				}
				
				LED_Status=0;
				TIM_Cmd(TIM3,DISABLE);
				RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3,DISABLE);
				RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, DISABLE);
			
				if(LED_Ctrl_Mode0TaskHandler==NULL)xTaskCreate(LED_Ctrl_Mode0,"LED_Ctrl_Mode0",512,NULL,2,&LED_Ctrl_Mode0TaskHandler);
				break;
			case 1:
				if(LED_Ctrl_Mode0TaskHandler!=NULL){
					vTaskDelete(LED_Ctrl_Mode0TaskHandler);
					LED_Ctrl_Mode0TaskHandler=NULL;
				}
				if(LED_Ctrl_Mode2TaskHandler!=NULL){
					vTaskDelete(LED_Ctrl_Mode2TaskHandler);
					LED_Ctrl_Mode2TaskHandler=NULL;
				}
				if(LED_Ctrl_Mode1TaskHandler==NULL)xTaskCreate(LED_Ctrl_Mode1,"LED_Ctrl_Mode1",512,NULL,2,&LED_Ctrl_Mode1TaskHandler);
				break;
			case 2:
				if(LED_Ctrl_Mode0TaskHandler!=NULL){
					vTaskDelete(LED_Ctrl_Mode0TaskHandler);
					LED_Ctrl_Mode0TaskHandler=NULL;
				}
				if(LED_Ctrl_Mode1TaskHandler!=NULL){
					vTaskDelete(LED_Ctrl_Mode1TaskHandler);
					LED_Ctrl_Mode1TaskHandler=NULL;
				}
				if(LED_Ctrl_Mode2TaskHandler==NULL)xTaskCreate(LED_Ctrl_Mode2,"LED_Ctrl_Mode2",512,NULL,2,&LED_Ctrl_Mode2TaskHandler);
				break;
		}
	}
}

void LED_PC13(void *arg){
	while(1){
		(void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
				RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC,ENABLE);  
				for(uint8_t i=0;i<=2;i++){
				GPIO_ResetBits(GPIOC,GPIO_Pin_13);
				vTaskDelay(250);
				GPIO_SetBits(GPIOC,GPIO_Pin_13);
				vTaskDelay(250);
				}
				RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC,DISABLE);
	}
}

int main(void){
	ConfigData_t SavedCfg;

	if(ConfigStore_Load(&SavedCfg)){
		LED_Mode = (SavedCfg.LedMode <= 2U)? SavedCfg.LedMode : 0U;
		LED_BrightnessMax = SavedCfg.BrightnessMax;
		LED_BrightnessMin = SavedCfg.BrightnessMin;
		LED_FlashLastTime = SavedCfg.FlashLastTime;
		LED_FlashGapTime = SavedCfg.FlashGapTime;
		LED_FlashCountSet = SavedCfg.FlashCountSet;
		MPU6050_IntSensitive = SavedCfg.MotionThr;
	}

	NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);
	MPU6050_INT_Init();
	MPU6050_Init();
	LED_Init();
	Bluetooth_Init();
	LED_PC13Init();
	
	xI2CMutex=xSemaphoreCreateMutex();
	FlashTime=(LED_FlashLastTime*100)/(LED_BrightnessMax-LED_BrightnessMin);
	GapTime=(LED_FlashGapTime*100);
	
	xTaskCreate(MPU6050_MotionTask,"MPU6050_Motion",512,NULL,2,&MPU6050_MotionTaskHandler);
	switch(LED_Mode){
		case 0:
			xTaskCreate(LED_Ctrl_Mode0,"LED_Ctrl_Mode0",512,NULL,2,&LED_Ctrl_Mode0TaskHandler);
			break;
		case 1:
			xTaskCreate(LED_Ctrl_Mode1,"LED_Ctrl_Mode1",512,NULL,2,&LED_Ctrl_Mode1TaskHandler);
			break;
		default:
			xTaskCreate(LED_Ctrl_Mode2,"LED_Ctrl_Mode2",512,NULL,2,&LED_Ctrl_Mode2TaskHandler);
			break;
	}
	xTaskCreate(Bluetooth_Transmit,"Bluetooth_Transmit",512,NULL,2,&Bluetooth_TaskHandler);
	xTaskCreate(Bluetooth_PowerOnTask,"Bluetooth_PowerOnTask",512,NULL,2,&Bluetooth_PowerOnTaskHandler);
	xTaskCreate(Bluetooth_ModeSwitchTask,"Bluetooth_ModeSwitchTask",512,NULL,3,&Bluetooth_ModeSwitchTaskHandler);
	xTaskCreate(LED_PC13,"LED_PC13",256,NULL,2,&LED_PC13TaskHandler);
	vTaskStartScheduler();
	
while(1){
	
}	
	
	
}

