#include <stdio.h>
#include <string.h>
#include "../include/mmu.h"
#include "../include/os_core.h"

/*
 * Stub temporal de la MMU para pruebas de la CLI (Luis) mientras Renzo
 * implementa el módulo real en src/mmu.c.
 *
 * No forma parte del núcleo definitivo: Makefile y los scripts de compilación
 * usarán automáticamente src/mmu.c en cuanto exista.
 */

typedef struct {
    int pid;
    int burst;
    int tam_kb;
    int total_paginas;
} StubProcesoMem;

static StubProcesoMem stub_tabla[MAX_PROCESOS];
static int stub_total = 0;
static PoliticaReemplazo stub_politica = REEMPLAZO_FIFO;

void mmu_inicializar(void) {
    memset(stub_tabla, 0, sizeof(stub_tabla));
    stub_total = 0;
    stub_politica = REEMPLAZO_FIFO;
}

void mmu_liberar_todo(void) {
    stub_total = 0;
}

bool mmu_registrar_proceso(int pid, int burst, int tam_kb) {
    if (pid <= 0 || burst <= 0 || tam_kb <= 0 || stub_total >= MAX_PROCESOS) {
        return false;
    }

    StubProcesoMem* entry = &stub_tabla[stub_total++];
    entry->pid = pid;
    entry->burst = burst;
    entry->tam_kb = tam_kb;
    entry->total_paginas = (tam_kb + TAM_PAGINA_KB - 1) / TAM_PAGINA_KB;
    return true;
}

void mmu_acceder_pagina(int pid, int indice_ref, int tick_actual) {
    (void)pid;
    (void)indice_ref;
    (void)tick_actual;
}

void mmu_liberar_proceso(int pid) {
    for (int i = 0; i < stub_total; i++) {
        if (stub_tabla[i].pid == pid) {
            for (int j = i; j < stub_total - 1; j++) {
                stub_tabla[j] = stub_tabla[j + 1];
            }
            stub_total--;
            break;
        }
    }
}

void mmu_set_politica(PoliticaReemplazo politica) {
    stub_politica = politica;
}

PoliticaReemplazo mmu_get_politica(void) {
    return stub_politica;
}

void mmu_imprimir_mem(void) {
    const char* nombre_pol = (stub_politica == REEMPLAZO_LRU) ? "LRU" : "FIFO";
    printf("==================================================\n");
    printf("  MAPA DE MEMORIA PRINCIPAL (%d KB / %d Marcos de %d KB)\n",
           RAM_KB, NUM_MARCOS, TAM_PAGINA_KB);
    printf("  Política de Reemplazo: %s | Conjunto Residente: %d marcos\n",
           nombre_pol, MAX_MARCOS_PROCESO);
    printf("==================================================\n");
    for (int i = 0; i < NUM_MARCOS; i += 2) {
        printf("Marco %02d : [FREE]               Marco %02d : [FREE]\n", i, i + 1);
    }
    printf("==================================================\n");
    printf("Marcos Ocupados: 0 / %d (0.00%%)\n", NUM_MARCOS);
    printf("[AVISO]: Ejecutando con stub temporal (tests/mmu_stub.c) sin src/mmu.c.\n");
}

bool mmu_imprimir_pagetable(int pid) {
    const StubProcesoMem* encontrado = NULL;
    for (int i = 0; i < stub_total; i++) {
        if (stub_tabla[i].pid == pid) {
            encontrado = &stub_tabla[i];
            break;
        }
    }
    if (encontrado == NULL) {
        return false;
    }

    const char* nombre_proc = "Desconocido";
    for (int i = 0; i < num_procesos; i++) {
        if (procesos[i].pid == pid) {
            nombre_proc = procesos[i].nombre;
            break;
        }
    }

    printf("==================================================\n");
    printf("  TABLA DE PÁGINAS - Proceso: %s (PID: %d)\n", nombre_proc, pid);
    printf("  Tamaño: %d KB | Total Páginas: %d | Marcos: 0/%d\n",
           encontrado->tam_kb, encontrado->total_paginas, MAX_MARCOS_PROCESO);
    printf("  [AVISO]: Stub temporal activo; secuencia real en src/mmu.c.\n");
    printf("==================================================\n");
    printf("Pág. Lógica | Marco Físico | Bit Presencia (P) | Info (Carga/Uso)\n");
    printf("-----------------------------------------------------------------\n");
    for (int p = 0; p < encontrado->total_paginas; p++) {
        printf("%-11d | %-12s | %-17d | %s\n", p, "-", 0, "No cargada");
    }
    printf("==================================================\n");
    return true;
}

void mmu_imprimir_pagefaults(void) {
    printf("HISTORIAL DE FALLOS DE PÁGINA Y REEMPLAZOS:\n");
    printf("(Sin registros: stub temporal tests/mmu_stub.c activo)\n");
    printf("\nRESUMEN DE MEMORIA:\n");
    printf("- Total Referencias : 0\n");
    printf("- Page Hits         : 0 (0.0%%)\n");
    printf("- Page Faults       : 0 (0.0%%)\n");
    printf("- Total Reemplazos  : 0\n");
}

void mmu_copiar_snapshot(MmuSnapshot* destino) {
    if (destino == NULL) {
        return;
    }
    memset(destino, 0, sizeof(*destino));
    destino->politica = stub_politica;
    for (int i = 0; i < NUM_MARCOS; i++) {
        destino->marcos[i].ocupado = false;
        destino->marcos[i].pid = -1;
        destino->marcos[i].pagina = -1;
    }
}
