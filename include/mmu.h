#ifndef MMU_H
#define MMU_H

#include <stdbool.h>

// ============================================================================
// CONSTANTES FIJAS DE ARQUITECTURA DE MEMORIA (FASE II)
// ============================================================================
#define RAM_KB 64
#define TAM_PAGINA_KB 8
#define NUM_MARCOS (RAM_KB / TAM_PAGINA_KB)
#define MAX_MARCOS_PROCESO 3

#define MMU_MAX_EVENTOS_VISTA 12
#define MMU_EVENTO_LEN 96

// ============================================================================
// POLÍTICAS DE REEMPLAZO DE PÁGINAS
// ============================================================================
typedef enum {
    REEMPLAZO_FIFO,
    REEMPLAZO_LRU
} PoliticaReemplazo;

// ============================================================================
// ESTRUCTURAS DE SNAPSHOT PARA LA INTERFAZ GRÁFICA (GUI RAYLIB)
// ============================================================================
typedef struct {
    bool ocupado;
    int pid;
    int pagina;
} MarcoVista;

typedef struct {
    MarcoVista marcos[NUM_MARCOS];
    PoliticaReemplazo politica;
    int marcos_ocupados;
    int total_referencias;
    int page_hits;
    int page_faults;
    int total_reemplazos;
    int total_eventos_recientes;
    char eventos_recientes[MMU_MAX_EVENTOS_VISTA][MMU_EVENTO_LEN];
} MmuSnapshot;

// ============================================================================
// CONTRATO PÚBLICO DE LA MMU
// Nota: Salvo mmu_inicializar() y mmu_liberar_todo() (al inicio/cierre sin hilos
// activos), todas las funciones asumen que el llamador mantiene mutex_sistema.
// ============================================================================

// Inicializa los 8 marcos en estado FREE, la política FIFO y contadores en 0.
void mmu_inicializar(void);

// Libera toda la memoria dinámica reservada por la MMU al cerrar el simulador.
void mmu_liberar_todo(void);

// Registra la tabla de páginas y la secuencia aleatoria de referencias de un proceso.
bool mmu_registrar_proceso(int pid, int burst, int tam_kb);

// Simula el acceso síncrono a ref_string[indice_ref] del proceso en ejecución.
void mmu_acceder_pagina(int pid, int indice_ref, int tick_actual);

// Libera todos los marcos físicos ocupados por el proceso indicado (a estado FREE).
void mmu_liberar_proceso(int pid);

// Cambia en caliente la política de reemplazo activa (FIFO o LRU).
void mmu_set_politica(PoliticaReemplazo politica);

// Devuelve la política de reemplazo activa.
PoliticaReemplazo mmu_get_politica(void);

// Imprime el mapa físico de la RAM (8 marcos de 8 KB) en la consola.
void mmu_imprimir_mem(void);

// Imprime la tabla de páginas y secuencia generada de un PID. Devuelve false si no existe.
bool mmu_imprimir_pagetable(int pid);

// Imprime el historial cronológico de hits/fallos/reemplazos y el resumen global.
void mmu_imprimir_pagefaults(void);

// Copia de forma ligera el estado actual de la MMU para renderizado en la GUI.
void mmu_copiar_snapshot(MmuSnapshot* destino);

#endif // MMU_H
