#pragma once
using SceUID = int;
enum { SCE_O_WRONLY = 2, SCE_O_CREAT = 0x200, SCE_O_TRUNC = 0x400 };
SceUID sceIoOpen(const char* path, int flags, int mode);
int sceIoWrite(SceUID file, const void* data, unsigned size);
int sceIoClose(SceUID file);
int sceIoRemove(const char* path);
