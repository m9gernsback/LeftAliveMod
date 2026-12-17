#pragma once
#include <windows.h>

namespace proxy {

// Loads real %SystemRoot%\System32\version.dll and resolves all 17 export pointers.
bool InitVersionProxy();
void ShutdownVersionProxy();

}  // namespace proxy
