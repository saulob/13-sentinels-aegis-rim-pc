/* A program that loads the Vulkan loader only through a library of its own, for the release check's counterproof. */
int tsr_vulkan_dependency(void);

int main(void) { return tsr_vulkan_dependency(); }
