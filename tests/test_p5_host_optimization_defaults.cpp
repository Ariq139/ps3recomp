#include "../p5_host_optimization_defaults.h"
#include <cstring>

int main()
{
    const char* name = "RSX_SPLIT_VP_SNAPSHOT";
#ifdef _WIN32
    if (_putenv_s(name, "")) return 1;
#else
    if (unsetenv(name)) return 1;
#endif
    p5_set_host_optimization_defaults();
    if (std::strcmp(p5_env_value(name), "1")) return 2;
#ifdef _WIN32
    if (_putenv_s(name, "0")) return 3;
#else
    if (setenv(name, "0", 1)) return 3;
#endif
    p5_set_host_optimization_defaults();
    if (std::strcmp(p5_env_value(name), "0")) return 4;
    return 0;
}
