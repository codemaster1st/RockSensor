#ifndef ROCK_DUAL_H
#define ROCK_DUAL_H
#include "DSP28x_Project.h"

/* No implicit transmitter build. The two targets share this source tree. */
#if defined(ROCK_V3) == defined(ROCK_V2)
#error Select exactly one of ROCK_V3 (master) and ROCK_V2 (passive SYNC)
#endif
#if DSP28_PLLCR != 6 || DSP28_DIVSEL != 2
#error Requires the 90 MHz RockSensor clock setup
#endif
#ifdef ROCK_V3
#define LOCAL_BOARD 3U
#else
#define LOCAL_BOARD 2U
#endif

/* Word-oriented U31 frames. The byte stream is MSB first. */
#define M_OPEN     1U
#define M_ARM      2U
#define M_STORE    3U
#define M_CLOSE    4U
#define M_PROBE    5U
#define M_FETCH    6U
#define M_CHUNK    7U
#define M_ABORT    8U
#define M_REPLY    0x80U
#define CHUNK_WORDS 240U
#define LINK_WORDS (CHUNK_WORDS + 14U)
typedef struct {
  Uint16 op, tag, status, count;
  Uint32 run, seq, x, y;
  Uint16 data[CHUNK_WORDS];
} link_frame_t;
enum dual_result {
  D_OK=0, D_CONFIG=1, D_PIN=2, D_PULSE=3, D_NOT_QUIET=4,
  D_FIRST=5, D_DRDY=6, D_GAP=7, D_SPI=8, D_TIMEOUT=9,
  D_LINK=10, D_STATE=11, D_FULL=12, D_SAVE=13, D_READ=14,
  D_MISMATCH=15, D_CRC=16, D_PENDING=17, D_SEND=18, D_EXPIRED=19
};
extern volatile Uint16 g_dual_role, g_dual_error, g_peer_error, g_dual_phase;
extern volatile Uint32 g_dual_run, g_dual_seq, g_dual_saved, g_peer_next;
extern volatile Uint32 g_first_cycles, g_span_cycles, g_drdy_edges, g_link_errors;
extern volatile Uint32 g_discard_cycles, g_sync_width_cycles;
extern volatile Uint16 g_dual_play;
extern link_frame_t msg;
void DualInit(void);
void DualPoll(void);
void DualCaptureService(void);
void DualPlayback(void);
void DualStatus(void);
Uint16 DualAdcInit(void);
Uint16 DualAcquire(void);
void DualRelease(void);
void LinkInit(void);
Uint16 LinkSend(const link_frame_t *m);
Uint16 LinkReceive(link_frame_t *m, Uint16 ms);
Uint16 LinkEncode(const link_frame_t *m, Uint16 *words);
Uint16 LinkDecode(const Uint16 *words, Uint16 n, link_frame_t *m);
Uint16 DualRequest(Uint16 op, Uint32 run, Uint32 seq, Uint32 x, Uint32 y);
#endif
