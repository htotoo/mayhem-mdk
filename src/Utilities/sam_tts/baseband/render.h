#ifndef RENDER_H
#define RENDER_H
#ifdef __cplusplus
extern "C" {
#endif

void Render(void);
void SetMouthThroat(unsigned char mouth, unsigned char throat);
void SAMStreamReset(void);

// Implemented by sam_tts_bb.cpp to stream 22050 Hz unsigned 8-bit PCM in real time
void sam_audio_emit_u8(unsigned char sample);
int sam_audio_should_abort(void);

#ifdef __cplusplus
}
#endif
#endif
