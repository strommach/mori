#include "version.h"

#include <stdio.h>

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    printf("mori-ctl %s\n", MORI_VERSION);
    return 0;
}
