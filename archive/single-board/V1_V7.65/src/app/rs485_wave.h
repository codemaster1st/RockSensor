#ifndef RS485_WAVE_H_
#define RS485_WAVE_H_

#include "DSP28x_Project.h"

void AppRs485RxMode(void);
void AppSendStringRs485(const char *msg);
void AppSendCommandFeedback(Uint16 cmd_id);
void AppSendHex32(Uint32 value);

#endif
