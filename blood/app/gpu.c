/* Graphics drivers look for these two names in the program's export table at start. Without them a laptop with two
   GPUs runs OpenGL on the integrated one, and OpenXR refuses a context that is not on the headset's GPU. Blood has
   no way to export data, so they are the port's only C. */
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
