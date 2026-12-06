/* apps/shell_main.c : the "shell" image: app_main simply runs the shell */
#include <tsos/kernel.h>
#include "shell.h"

void app_main(void *arg)
{
    (void)arg;
    shell_run();
}
