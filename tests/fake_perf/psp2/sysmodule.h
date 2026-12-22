#pragma once
enum SceSysmoduleModuleId { SCE_SYSMODULE_PERF = 0x0005 };
extern "C" int sceSysmoduleLoadModule(SceSysmoduleModuleId id);
