#ifndef SAM_H
#define SAM_H
#ifdef __cplusplus
extern "C" {
#endif

void SetInput(const char *_input);
void SetSpeed(unsigned char _speed);
void SetPitch(unsigned char _pitch);
void SetMouth(unsigned char _mouth);
void SetThroat(unsigned char _throat);
void SetSingmode(int enable);
int SAMMain(void);

#ifdef __cplusplus
}
#endif
#endif
