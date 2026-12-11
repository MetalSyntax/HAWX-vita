#pragma once
// Configuración propia de este juego (el resto de source/ es común a los ports iOS de la familia;
// se sincroniza con tools/sync_runtime.sh desde Ferrari-GT-Evolution-vita).
#define PORT_NAME "Tom Clancy's H.A.W.X"
#define PORT_SLUG "hawx"
#define PORT_EXEC "Hawx"            // CFBundleExecutable
#define PORT_ROTATION 1                // drawable vertical -> 1 landscape-right, 2 landscape-left, 0 vertical
#define PORT_STRETCH 0                 // 0 = conservar aspecto (816x544 con barras), 1 = estirar a 960x544
#define PORT_SYSTEM_VERSION "3.1.3"    // [UIDevice systemVersion]
#define PORT_DEVICE_MACHINE "iPhone2,1" // hw.machine (3GS)
#define GLES_POOL_MB 24
#define PORT_ACCEL_FROM_STICK 1        // stick izquierdo = inclinación del teléfono
#define PORT_NATIVE_HUD_HIDE 1         // patch.c oculta los controles virtuales en gameswf (sin glGetFloatv por draw)
#define PORT_NATIVE_CONTROLS 1         // patch.c mapea los botones físicos directamente a GamePad
