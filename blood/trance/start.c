/* What Blood cannot say about a program. The first two names are looked for by graphics drivers: without them a laptop with two
   graphics chips draws on the slower one, and OpenXR refuses a picture that is not on the headset's. The rest makes it a program
   without a console window. */
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
#pragma comment(linker, "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup")
