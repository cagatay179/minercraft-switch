/* MinerCraft - Switch portu, asama 0: derleme duzenini sinayan iskelet */
#include <stdio.h>
#include <switch.h>

int main(void) {
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    printf("MinerCraft Switch portu - asama 0\n\n");
    printf("Derleme duzeni calisiyor.\n");
    printf("Cikmak icin + tusuna bas.\n");

    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
    return 0;
}
