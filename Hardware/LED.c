#include "stm32f10x.h"                  // Device header

uint8_t Brightness=0;

void LED_Init(void){
		RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB,ENABLE);
		GPIO_InitTypeDef GPIO_InitStructure;
		GPIO_InitStructure.GPIO_Mode=GPIO_Mode_AF_PP;
		GPIO_InitStructure.GPIO_Pin=GPIO_Pin_5;
		GPIO_InitStructure.GPIO_Speed=GPIO_Speed_50MHz;
		GPIO_Init(GPIOB,&GPIO_InitStructure);
		/*GPIOA初始化*/
	
		RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
		GPIO_PinRemapConfig(GPIO_PartialRemap_TIM3, ENABLE);
	
		RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3,ENABLE);
	
		TIM_InternalClockConfig(TIM3);
	
		TIM_TimeBaseInitTypeDef TIM3_TimeBaseInitStructure;
		TIM3_TimeBaseInitStructure.TIM_ClockDivision=TIM_CKD_DIV1;
		TIM3_TimeBaseInitStructure.TIM_CounterMode=TIM_CounterMode_Up;
		TIM3_TimeBaseInitStructure.TIM_Period=100 - 1;
		TIM3_TimeBaseInitStructure.TIM_Prescaler=720 -1;
		TIM3_TimeBaseInitStructure.TIM_RepetitionCounter=0;
		TIM_TimeBaseInit(TIM3,&TIM3_TimeBaseInitStructure);
	
		TIM_OCInitTypeDef OC_InitStructure;
		TIM_OCStructInit(&OC_InitStructure);
		OC_InitStructure.TIM_OCMode=TIM_OCMode_PWM1;
		OC_InitStructure.TIM_OCPolarity=TIM_OCPolarity_High;
		OC_InitStructure.TIM_OutputState=TIM_OutputState_Enable;
		OC_InitStructure.TIM_Pulse=0;
		TIM_OC2Init(TIM3,&OC_InitStructure);
		
		TIM_Cmd(TIM3,ENABLE);
		
		TIM_SetCompare2(TIM3, 0);
		
		TIM_Cmd(TIM3,DISABLE);
		RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3,DISABLE);
}

void PWM_SetCompare(uint16_t Compare)
{
	TIM_SetCompare2(TIM3, Compare);
}

void LED_PC13Init(void){
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC,ENABLE);
	GPIO_InitTypeDef GPIO_InitStructure;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_InitStructure.GPIO_Pin =  GPIO_Pin_13;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(GPIOC,&GPIO_InitStructure);
	GPIO_SetBits(GPIOC,GPIO_Pin_13);
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC,DISABLE);
}


