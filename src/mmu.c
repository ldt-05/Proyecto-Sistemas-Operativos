// MMU: memoria paginada bajo demanda con reemplazo local FIFO o LRU.
//
// La MMU no toca el PCB. Guarda sus propias estructuras y las une a cada
// proceso por su PID:
//   - ram[]     : los 8 marcos fisicos (libre u ocupado, de que PID y que pagina).
//   - tablas[]  : una tabla de paginas por proceso, con su secuencia de referencias.
//   - historial : cada acceso (hit, fallo o reemplazo), en orden cronologico.
//
// Todas las funciones, salvo mmu_inicializar y mmu_liberar_todo, se llaman con
// mutex_sistema tomado (ver include/mmu.h).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/mmu.h"
#include "../include/os_core.h"

#define SIN_MARCO -1
#define SIN_TICK -1

// Un marco fisico de la RAM.
typedef struct {
    bool ocupado;
    int pid;
    int pagina;
} Marco;

// Una fila de la tabla de paginas.
typedef struct {
    int marco;            // Marco fisico donde esta, o SIN_MARCO
    bool presente;        // Bit de Presencia (P)
    int tick_carga;       // Tick en que entro a RAM (lo usa FIFO)
    int tick_ultimo_uso;  // Tick del ultimo acceso (lo usa LRU)
} PageTableEntry;

// Tabla de paginas de un proceso, unida a el por su PID.
typedef struct {
    int pid;
    int tam_kb;
    int total_paginas;
    PageTableEntry* paginas;  // total_paginas filas
    int* referencias;         // Secuencia aleatoria, una pagina por tick de rafaga
    int num_referencias;      // Igual al burst del proceso
    int marcos_usados;        // Paginas en RAM ahora (maximo MAX_MARCOS_PROCESO)
} PageTable;

typedef enum {
    EVENTO_HIT,
    EVENTO_FALLO,       // Fallo resuelto con un marco libre
    EVENTO_REEMPLAZO    // Fallo resuelto expulsando una pagina
} TipoEvento;

// Un acceso a memoria, para el comando pagefaults y la GUI.
typedef struct {
    TipoEvento tipo;
    int tick;
    int pid;
    int pagina;
    int marco;
    int pid_victima;              // Solo en reemplazos
    int pagina_victima;           // Solo en reemplazos
    bool por_ram_llena;           // El reemplazo ocurrio sin cuota llena, por falta de marcos
    PoliticaReemplazo politica;   // Politica activa en ese momento
} EventoMemoria;

static Marco ram[NUM_MARCOS];
static PageTable tablas[MAX_PROCESOS];
static int num_tablas = 0;
static PoliticaReemplazo politica_activa = REEMPLAZO_FIFO;

static EventoMemoria* historial = NULL;
static int historial_len = 0;
static int historial_cap = 0;

static int total_referencias = 0;
static int page_hits = 0;
static int page_faults = 0;
static int total_reemplazos = 0;

// ----------------------------- Utilidades ------------------------------

static const char* nombre_politica(PoliticaReemplazo politica) {
    return politica == REEMPLAZO_LRU ? "LRU" : "FIFO";
}

static PageTable* buscar_tabla(int pid) {
    for (int i = 0; i < num_tablas; i++) {
        if (tablas[i].pid == pid) return &tablas[i];
    }
    return NULL;
}

// Nombre del proceso para los reportes; se lee del PCB sin modificarlo.
static const char* nombre_proceso(int pid) {
    for (int i = 0; i < num_procesos; i++) {
        if (procesos[i].pid == pid) return procesos[i].nombre;
    }
    return "?";
}

static void liberar_tabla(PageTable* t) {
    free(t->paginas);
    free(t->referencias);
    memset(t, 0, sizeof(*t));
}

// Imprime un texto y lo rellena con espacios hasta "ancho" caracteres visibles.
// Cuenta caracteres y no bytes, para que los acentos en UTF-8 no descuadren.
static void imprimir_relleno(const char* texto, int ancho) {
    int visibles = 0;
    for (const char* c = texto; *c != '\0'; c++) {
        if (((unsigned char)*c & 0xC0) != 0x80) visibles++;
    }
    printf("%s", texto);
    for (int i = visibles; i < ancho; i++) putchar(' ');
}

// --------------------------- Ciclo de vida -----------------------------

void mmu_inicializar(void) {
    for (int i = 0; i < NUM_MARCOS; i++) {
        ram[i] = (Marco){false, -1, -1};
    }
    num_tablas = 0;
    politica_activa = REEMPLAZO_FIFO;
    historial = NULL;
    historial_len = 0;
    historial_cap = 0;
    total_referencias = 0;
    page_hits = 0;
    page_faults = 0;
    total_reemplazos = 0;
}

void mmu_liberar_todo(void) {
    for (int i = 0; i < num_tablas; i++) {
        liberar_tabla(&tablas[i]);
    }
    free(historial);
    mmu_inicializar();
}

bool mmu_registrar_proceso(int pid, int burst, int tam_kb) {
    if (pid <= 0 || burst <= 0 || tam_kb <= 0) return false;

    // Redondeo hacia arriba sin desbordar: equivale a ceil(tam_kb / 8.0).
    int total_paginas = tam_kb / TAM_PAGINA_KB + (tam_kb % TAM_PAGINA_KB != 0);

    PageTableEntry* paginas = malloc((size_t)total_paginas * sizeof(PageTableEntry));
    int* referencias = malloc((size_t)burst * sizeof(int));
    if (paginas == NULL || referencias == NULL) {
        free(paginas);
        free(referencias);
        return false;
    }

    for (int i = 0; i < total_paginas; i++) {
        paginas[i] = (PageTableEntry){SIN_MARCO, false, SIN_TICK, SIN_TICK};
    }
    // srand() se llama una vez al arrancar el simulador (main.c).
    for (int i = 0; i < burst; i++) {
        referencias[i] = rand() % total_paginas;
    }

    // Si el PID ya tenia tabla (por ejemplo, tras deshacer un load), se reemplaza.
    PageTable* t = buscar_tabla(pid);
    if (t != NULL) {
        mmu_liberar_proceso(pid);
        liberar_tabla(t);
    } else {
        if (num_tablas >= MAX_PROCESOS) {
            free(paginas);
            free(referencias);
            return false;
        }
        t = &tablas[num_tablas++];
    }

    *t = (PageTable){pid, tam_kb, total_paginas, paginas, referencias, burst, 0};
    return true;
}

void mmu_liberar_proceso(int pid) {
    PageTable* t = buscar_tabla(pid);
    if (t == NULL) return;

    // La tabla y la secuencia se conservan para poder consultarlas con pagetable.
    for (int i = 0; i < t->total_paginas; i++) {
        PageTableEntry* e = &t->paginas[i];
        if (!e->presente) continue;
        ram[e->marco] = (Marco){false, -1, -1};
        e->presente = false;
        e->marco = SIN_MARCO;
    }
    t->marcos_usados = 0;
}

void mmu_set_politica(PoliticaReemplazo politica) {
    politica_activa = politica;
}

PoliticaReemplazo mmu_get_politica(void) {
    return politica_activa;
}

// ------------------------------ Accesos --------------------------------

static void registrar_evento(EventoMemoria evento) {
    if (historial_len == historial_cap) {
        int nueva_cap = historial_cap == 0 ? 64 : historial_cap * 2;
        EventoMemoria* nuevo = realloc(historial, (size_t)nueva_cap * sizeof(EventoMemoria));
        if (nuevo == NULL) {
            fprintf(stderr, "[ERROR]: Sin memoria para el historial de la MMU.\n");
            return;
        }
        historial = nuevo;
        historial_cap = nueva_cap;
    }
    historial[historial_len++] = evento;
}

static int buscar_marco_libre(void) {
    for (int i = 0; i < NUM_MARCOS; i++) {
        if (!ram[i].ocupado) return i;
    }
    return SIN_MARCO;
}

// Devuelve true si la pagina "a" debe salir antes que "b" segun la politica activa:
// FIFO mira el tick de carga; LRU, el tick de ultimo uso.
static bool sale_antes(const PageTableEntry* a, const PageTableEntry* b) {
    if (politica_activa == REEMPLAZO_LRU) return a->tick_ultimo_uso < b->tick_ultimo_uso;
    return a->tick_carga < b->tick_carga;
}

// Reemplazo local: elige la victima solo entre las paginas residentes del propio proceso.
static int elegir_victima_local(const PageTable* t) {
    int victima = -1;
    for (int i = 0; i < t->total_paginas; i++) {
        if (!t->paginas[i].presente) continue;
        if (victima == -1 || sale_antes(&t->paginas[i], &t->paginas[victima])) victima = i;
    }
    return victima;
}

// Caso limite: la RAM esta llena y el proceso no tiene ninguna pagina propia que
// expulsar (solo pasa con 3 o mas procesos vivos a la vez). Se elige la victima
// entre todos los marcos con la misma politica, para no dejar el acceso sin servir.
static int elegir_marco_victima_global(void) {
    int marco = SIN_MARCO;
    const PageTableEntry* mejor = NULL;
    for (int i = 0; i < NUM_MARCOS; i++) {
        PageTable* t = buscar_tabla(ram[i].pid);
        if (t == NULL) continue;
        const PageTableEntry* e = &t->paginas[ram[i].pagina];
        if (mejor == NULL || sale_antes(e, mejor)) {
            mejor = e;
            marco = i;
        }
    }
    return marco;
}

static void cargar_pagina(PageTable* t, int pagina, int marco, int tick) {
    ram[marco] = (Marco){true, t->pid, pagina};
    t->paginas[pagina] = (PageTableEntry){marco, true, tick, tick};
    t->marcos_usados++;
}

// Saca la pagina del marco indicado y la marca como no presente en su tabla.
static void expulsar_marco(int marco) {
    PageTable* duena = buscar_tabla(ram[marco].pid);
    if (duena != NULL) {
        PageTableEntry* e = &duena->paginas[ram[marco].pagina];
        e->presente = false;
        e->marco = SIN_MARCO;
        duena->marcos_usados--;
    }
    ram[marco] = (Marco){false, -1, -1};
}

void mmu_acceder_pagina(int pid, int indice_ref, int tick_actual) {
    PageTable* t = buscar_tabla(pid);
    if (t == NULL || indice_ref < 0 || indice_ref >= t->num_referencias) return;

    int pagina = t->referencias[indice_ref];
    PageTableEntry* entrada = &t->paginas[pagina];
    EventoMemoria evento = {EVENTO_HIT, tick_actual, pid, pagina, entrada->marco,
                            -1, -1, false, politica_activa};
    total_referencias++;

    // Page Hit: la pagina ya esta en RAM.
    if (entrada->presente) {
        page_hits++;
        // El ultimo uso se actualiza siempre, para que LRU tenga datos correctos
        // aunque se cambie de FIFO a LRU en caliente. FIFO no lo usa.
        entrada->tick_ultimo_uso = tick_actual;
        registrar_evento(evento);
        return;
    }

    // Page Fault: la pagina no esta en RAM.
    page_faults++;
    int marco = SIN_MARCO;
    if (t->marcos_usados < MAX_MARCOS_PROCESO) {
        marco = buscar_marco_libre();
    }

    if (marco != SIN_MARCO) {
        evento.tipo = EVENTO_FALLO;
    } else {
        // Cuota de 3 marcos llena (o RAM llena): hay que expulsar una pagina.
        evento.tipo = EVENTO_REEMPLAZO;
        evento.por_ram_llena = t->marcos_usados < MAX_MARCOS_PROCESO;

        int victima = elegir_victima_local(t);
        marco = victima != -1 ? t->paginas[victima].marco : elegir_marco_victima_global();
        if (marco == SIN_MARCO) return;  // Imposible con 8 marcos, pero nunca colapsar

        evento.pid_victima = ram[marco].pid;
        evento.pagina_victima = ram[marco].pagina;
        expulsar_marco(marco);
        total_reemplazos++;
    }

    cargar_pagina(t, pagina, marco, tick_actual);
    evento.marco = marco;
    registrar_evento(evento);
}

// ------------------------------ Reportes -------------------------------

void mmu_imprimir_mem(void) {
    int ocupados = 0;
    printf("==================================================\n");
    printf("  MAPA DE MEMORIA PRINCIPAL (%d KB / %d Marcos de %d KB)\n",
           RAM_KB, NUM_MARCOS, TAM_PAGINA_KB);
    printf("  Política de Reemplazo: %s | Conjunto Residente: %d marcos\n",
           nombre_politica(politica_activa), MAX_MARCOS_PROCESO);
    printf("==================================================\n");

    // Dos columnas: marcos 0-3 a la izquierda y 4-7 a la derecha.
    int mitad = NUM_MARCOS / 2;
    for (int fila = 0; fila < mitad; fila++) {
        for (int col = 0; col < 2; col++) {
            int i = fila + col * mitad;
            char celda[48];
            if (ram[i].ocupado) {
                snprintf(celda, sizeof(celda), "[PID %d - Pág %d]", ram[i].pid, ram[i].pagina);
            } else {
                snprintf(celda, sizeof(celda), "[FREE]");
            }
            printf("Marco %02d : ", i);
            if (col == 0) {
                imprimir_relleno(celda, 22);
            } else {
                printf("%s\n", celda);
            }
        }
    }
    for (int i = 0; i < NUM_MARCOS; i++) {
        if (ram[i].ocupado) ocupados++;
    }

    printf("==================================================\n");
    printf("Marcos Ocupados: %d / %d (%.2f%%)\n",
           ocupados, NUM_MARCOS, 100.0 * ocupados / NUM_MARCOS);
}

bool mmu_imprimir_pagetable(int pid) {
    const PageTable* t = buscar_tabla(pid);
    if (t == NULL) return false;

    printf("==================================================\n");
    printf("  TABLA DE PÁGINAS - Proceso: %s (PID: %d)\n", nombre_proceso(pid), pid);
    printf("  Tamaño: %d KB | Total Páginas: %d | Marcos: %d/%d\n",
           t->tam_kb, t->total_paginas, t->marcos_usados, MAX_MARCOS_PROCESO);
    printf("  Secuencia Generada (%d ticks): [", t->num_referencias);
    for (int i = 0; i < t->num_referencias; i++) {
        printf("%s%d", i > 0 ? ", " : "", t->referencias[i]);
    }
    printf("]\n");
    printf("==================================================\n");
    printf("Pág. Lógica | Marco Físico | Bit Presencia (P) | Info (Carga/Uso)\n");
    printf("-----------------------------------------------------------------\n");

    for (int i = 0; i < t->total_paginas; i++) {
        const PageTableEntry* e = &t->paginas[i];
        if (e->presente) {
            printf("%-11d | %-12d | %-17d | Tick carga: %d | Último uso: %d\n",
                   i, e->marco, 1, e->tick_carga, e->tick_ultimo_uso);
        } else {
            printf("%-11d | %-12s | %-17d | No cargada\n", i, "-", 0);
        }
    }
    printf("==================================================\n");
    return true;
}

void mmu_imprimir_pagefaults(void) {
    printf("HISTORIAL DE FALLOS DE PÁGINA Y REEMPLAZOS:\n");
    if (historial_len == 0) {
        printf("(Sin accesos a memoria todavía)\n");
    }

    for (int i = 0; i < historial_len; i++) {
        const EventoMemoria* ev = &historial[i];
        printf("[Tick %d] PID %d (%s) -> Ref Pág %d : ",
               ev->tick, ev->pid, nombre_proceso(ev->pid), ev->pagina);

        if (ev->tipo == EVENTO_HIT) {
            printf("PAGE HIT -> En Marco %d\n", ev->marco);
        } else if (ev->tipo == EVENTO_FALLO) {
            printf("PAGE FAULT -> Asignado Marco %d\n", ev->marco);
        } else if (ev->pid_victima == ev->pid) {
            printf("PAGE FAULT (%s) -> REEMPLAZO %s: Sale Pág %d (Marco %d), Entra Pág %d\n",
                   ev->por_ram_llena ? "RAM llena" : "Cuota llena",
                   nombre_politica(ev->politica), ev->pagina_victima, ev->marco, ev->pagina);
        } else {
            printf("PAGE FAULT (RAM llena) -> REEMPLAZO %s: Sale PID %d Pág %d (Marco %d), "
                   "Entra Pág %d\n",
                   nombre_politica(ev->politica), ev->pid_victima, ev->pagina_victima,
                   ev->marco, ev->pagina);
        }
    }

    printf("\nRESUMEN DE MEMORIA:\n");
    printf("- Total Referencias : %d\n", total_referencias);
    printf("- Page Hits         : %d (%.1f%%)\n", page_hits,
           total_referencias ? 100.0 * page_hits / total_referencias : 0.0);
    printf("- Page Faults       : %d (%.1f%%)\n", page_faults,
           total_referencias ? 100.0 * page_faults / total_referencias : 0.0);
    printf("- Total Reemplazos  : %d\n", total_reemplazos);
}

// ------------------------------ Snapshot GUI ---------------------------

// Texto corto y sin acentos de un evento, para el panel de la GUI.
static void formatear_evento_corto(const EventoMemoria* ev, char* destino, size_t tam) {
    if (ev->tipo == EVENTO_HIT) {
        snprintf(destino, tam, "[T%d] PID %d Pag %d: HIT (Marco %d)",
                 ev->tick, ev->pid, ev->pagina, ev->marco);
    } else if (ev->tipo == EVENTO_FALLO) {
        snprintf(destino, tam, "[T%d] PID %d Pag %d: FAULT -> Marco %d",
                 ev->tick, ev->pid, ev->pagina, ev->marco);
    } else {
        snprintf(destino, tam, "[T%d] PID %d Pag %d: %s sale PID %d Pag %d (Marco %d)",
                 ev->tick, ev->pid, ev->pagina, nombre_politica(ev->politica),
                 ev->pid_victima, ev->pagina_victima, ev->marco);
    }
}

void mmu_copiar_snapshot(MmuSnapshot* destino) {
    if (destino == NULL) return;
    memset(destino, 0, sizeof(*destino));

    for (int i = 0; i < NUM_MARCOS; i++) {
        destino->marcos[i] = (MarcoVista){ram[i].ocupado, ram[i].pid, ram[i].pagina};
        if (ram[i].ocupado) destino->marcos_ocupados++;
    }
    destino->politica = politica_activa;
    destino->total_referencias = total_referencias;
    destino->page_hits = page_hits;
    destino->page_faults = page_faults;
    destino->total_reemplazos = total_reemplazos;

    // Los ultimos eventos, del mas antiguo al mas reciente.
    int cantidad = historial_len < MMU_MAX_EVENTOS_VISTA ? historial_len : MMU_MAX_EVENTOS_VISTA;
    int primero = historial_len - cantidad;
    for (int i = 0; i < cantidad; i++) {
        formatear_evento_corto(&historial[primero + i], destino->eventos_recientes[i],
                               MMU_EVENTO_LEN);
    }
    destino->total_eventos_recientes = cantidad;
}
