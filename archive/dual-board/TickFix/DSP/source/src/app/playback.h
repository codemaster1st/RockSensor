#ifndef PLAYBACK_H_
#define PLAYBACK_H_

#include "DSP28x_Project.h"

typedef unsigned char Uint8;

/* 应用状态由独立状态模块定义；兼容既有回放调用方。 */
#include "app_state.h"

/* 仅PLAYING前台调用，阻塞至下载完成、停止或错误。
 * 每完整1000点段发送后接收STOP/PSTP，窗口20 ms；温压任务在此暂停。
 * 返回后由app.c恢复接收、清停止标志并安排温压更新。 */
void ServicePlaybackState(void);
Uint16 ServicePlaybackRxWindow(Uint16 window_ms);

#endif
