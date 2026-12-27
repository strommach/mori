#include <stdio.h>

#define MORI_VERSION "0.1.0-dev"

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    printf("mori-ctl %s\n", MORI_VERSION);
    return 0;
}
