/* A library without vkGetInstanceProcAddr, as a damaged Vulkan installation leaves one. Only test targets load it. */
#ifdef _WIN32
__declspec(dllexport)
#endif
int tsr_test_no_vulkan_here(void) { return 0; }
