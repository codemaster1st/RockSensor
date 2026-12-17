#ifndef PLAYBACK_H_
#define PLAYBACK_H_

#include "DSP28x_Project.h"

typedef unsigned char Uint8;

typedef enum
{
  APP_STATE_IDLE = 0,
  APP_STATE_CAPTURING,
  APP_STATE_PLAYING,
  APP_STATE_FULL,
  APP_STATE_ERROR
} app_state_t;

void ServicePlaybackState(void);

#endif
