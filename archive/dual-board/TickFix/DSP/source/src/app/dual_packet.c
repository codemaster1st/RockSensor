#include "dual.h"
#include "nand_log.h"

Uint16 LinkEncode(const link_frame_t *m, Uint16 *w)
{
  Uint16 i;
  if(m->count > CHUNK_WORDS || m->op > 255U) return 0;
  w[0]=0xD53AU; w[1]=0x0100U | m->op; w[2]=m->tag;
  w[3]=m->status; w[4]=m->count;
  Commit_SetU32(w,5U,m->run);
  Commit_SetU32(w,7U,m->seq);
  Commit_SetU32(w,9U,m->x);
  Commit_SetU32(w,11U,m->y);
  for(i=0;i<m->count;++i) w[13U+i]=m->data[i];
  w[13U+m->count] = CRC16_Words(w,13UL+m->count);
  return 14U+m->count;
}
Uint16 LinkDecode(const Uint16 *w, Uint16 n, link_frame_t *m)
{
  Uint16 i;
  if(n<14U || n>LINK_WORDS || w[0]!=0xD53AU || (w[1]>>8)!=1U ||
     w[4]!=n-14U || CRC16_Words(w,n-1U)!=w[n-1U]) return 0U;
  m->op=w[1]&255U; m->tag=w[2]; m->status=w[3]; m->count=w[4];
  m->run=Commit_GetU32(w,5U);
  m->seq=Commit_GetU32(w,7U);
  m->x=Commit_GetU32(w,9U);
  m->y=Commit_GetU32(w,11U);
  for(i=0;i<m->count;++i) m->data[i]=w[13U+i];
  return 1U;
}
