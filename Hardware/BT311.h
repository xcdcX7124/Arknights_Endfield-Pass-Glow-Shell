#ifndef __BT311_H
#define __BT311_H

#include <stdio.h>

void Bluetooth_Init(void);
void Bluetooth_SendByte(uint8_t Byte);
void Bluetooth_SendString(char *String);
uint16_t Bluetooth_ReceiveData(void);
void Bluetooth_Wakeup(void);
void Bluetooth_ATcmd(char *String);

void Serial_Printf(char *format, ...);

extern char BlueSerial_RxPacket[100];		
extern char Bluetooth_Sleep[12];
extern uint8_t BlueSerial_RxFlag;	
extern volatile uint8_t Bluetooth_OK;

#endif
