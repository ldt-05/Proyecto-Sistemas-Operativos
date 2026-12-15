#include "gui.h"
#include "../include/os_core.h"
#include "../include/scheduler.h"
#include "../include/mmu.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

// Estado compartido del simulador.
PCB procesos[MAX_PROCESOS];
int num_procesos = 0;
bool simulador_activo = true;
pthread_mutex_t mutex_sistema;

// clock_ticks se encuentra definido en scheduler.c.

int main(void) {
    pthread_t hilo_cli;

#ifdef _WIN32
    // Configurar consola de Windows en UTF-8 para mostrar tildes correctamente.
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

    // Inicializar la MMU antes de arrancar los hilos del simulador.
    srand((unsigned int)time(NULL));
    mmu_inicializar();

    // Inicializar el mecanismo de sincronizacion.
    if (pthread_mutex_init(&mutex_sistema, NULL) != 0) {
        fprintf(stderr, "No se pudo iniciar el mutex.\n");
        mmu_liberar_todo();
        return 1;
    }

    // Iniciar el hilo del motor de planificacion.
    if (!motor_iniciar()) {
        fprintf(stderr, "No se pudo iniciar el motor.\n");
        mmu_liberar_todo();
        pthread_mutex_destroy(&mutex_sistema);
        return 1;
    }

    // Iniciar el hilo de la interfaz de comandos.
    if (pthread_create(
            &hilo_cli,
            NULL,
            HiloCLI,
            NULL
        ) != 0) {

        fprintf(stderr, "No se pudo iniciar la CLI.\n");

        pthread_mutex_lock(&mutex_sistema);
        simulador_activo = false;
        pthread_mutex_unlock(&mutex_sistema);

        motor_finalizar();
        mmu_liberar_todo();
        pthread_mutex_destroy(&mutex_sistema);

        return 1;
    }

    puts("[GUI] Interfaz grafica iniciada.");
    puts("[GUI] Puedes seguir usando la CLI en esta misma terminal.");

    // Ejecutar la ventana en el hilo principal.
    gui_ejecutar();

    // Comprobar si el simulador continua activo.
    pthread_mutex_lock(&mutex_sistema);
    bool activo = simulador_activo;
    pthread_mutex_unlock(&mutex_sistema);

    if (activo) {
        puts(
            "[GUI] La ventana fue cerrada. "
            "Escribe 'exit' en la terminal para finalizar."
        );
    }

    // Esperar el cierre de la CLI.
    pthread_join(hilo_cli, NULL);

    // Finalizar el motor y liberar los recursos.
    motor_finalizar();
    mmu_liberar_todo();
    pthread_mutex_destroy(&mutex_sistema);

    return 0;
}
