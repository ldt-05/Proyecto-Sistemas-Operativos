#include "gui_mem.h"
#include "gui_style.h"

#include <stdio.h>

static const Color PANEL = {25, 34, 51, 255};
static const Color SUAVE = {160, 176, 196, 255};
static const Color BORDE = {52, 66, 87, 255};

/* Misma paleta y regla PID % 6 que color_proceso() en gui_gantt.c.
 * Se conserva el archivo Gantt de Fase I sin modificaciones. */
static Color color_marco(int pid) {
    const Color colores[] = {
        {74, 144, 226, 255}, {73, 187, 143, 255},
        {169, 113, 218, 255}, {224, 150, 69, 255},
        {214, 99, 119, 255}, {55, 171, 189, 255}
    };
    return pid < 0 ? (Color){91, 100, 116, 255}
                   : colores[(unsigned int)pid % 6];
}

/* Reduce el tamano de texto antes de recortarlo al area disponible. */
static void texto_ajustado(const char* texto, Rectangle area, float size,
                           Color color) {
    while (size > 10.0f && gui_texto_ancho(texto, size) > area.width) {
        size -= 1.0f;
    }
    BeginScissorMode((int)area.x, (int)area.y, (int)area.width,
                     (int)area.height);
    gui_texto(texto, area.x, area.y, size, color);
    EndScissorMode();
}

static void dibujar_marco(const MarcoVista* marco, int indice, Rectangle r) {
    Color color = marco->ocupado ? color_marco(marco->pid) : BORDE;
    DrawRectangleRec(r, (Color){39, 48, 64, 255});
    DrawRectangleRec((Rectangle){r.x, r.y, 5, r.height}, color);
    DrawRectangleLinesEx(r, 1, color);
    gui_texto(TextFormat("Marco %02d", indice), r.x + 10, r.y + 5, 13, SUAVE);
    char estado[64];
    if (marco->ocupado) {
        snprintf(estado, sizeof(estado), "PID %d / Pag %d", marco->pid,
                 marco->pagina);
    } else {
        snprintf(estado, sizeof(estado), "FREE");
    }
    texto_ajustado(estado, (Rectangle){r.x + 10, r.y + 23,
                    r.width - 16, r.height - 24}, 15, RAYWHITE);
}

static void dibujar_eventos(const MmuSnapshot* m, Rectangle r, int* scroll) {
    int total = m->total_eventos_recientes;
    if (total < 0) total = 0;
    if (total > MMU_MAX_EVENTOS_VISTA) total = MMU_MAX_EVENTOS_VISTA;

    gui_texto("EVENTOS RECIENTES", r.x, r.y, 16, RAYWHITE);
    int visibles = (int)(r.height - 47) / 19;
    if (visibles < 1) visibles = 1;
    if (visibles > MMU_MAX_EVENTOS_VISTA) visibles = MMU_MAX_EVENTOS_VISTA;
    int max_scroll = total > visibles ? total - visibles : 0;
    if (CheckCollisionPointRec(GetMousePosition(), r)) {
        float giro = GetMouseWheelMove();
        if (giro > 0) ++*scroll;
        if (giro < 0) --*scroll;
    }
    if (*scroll < 0) *scroll = 0;
    if (*scroll > max_scroll) *scroll = max_scroll;

    if (total == 0) {
        gui_texto("Sin eventos registrados", r.x, r.y + 29, 13, SUAVE);
        return;
    }

    // El contrato conserva eventos recientes; se muestran en el orden recibido.
    int fin = total - *scroll;
    int inicio = fin > visibles ? fin - visibles : 0;
    for (int i = inicio; i < fin; ++i) {
        float y = r.y + 24 + (i - inicio) * 19;
        if ((i - inicio) % 2 == 0) {
            DrawRectangleRec((Rectangle){r.x, y, r.width, 18},
                             (Color){33, 43, 62, 255});
        }
        // Copia acotada: aun si la cadena fuente no termina en NUL.
        char evento[MMU_EVENTO_LEN + 1];
        snprintf(evento, sizeof(evento), "%.*s", MMU_EVENTO_LEN,
                 m->eventos_recientes[i]);
        texto_ajustado(evento, (Rectangle){r.x + 4, y + 2,
                       r.width - 8, 16}, 13, RAYWHITE);
    }
    gui_texto(TextFormat("%d-%d / %d | rueda: historial", inicio + 1, fin, total),
              r.x, r.y + r.height - 15, 12, SUAVE);
}

void gui_dibujar_memoria(const MmuSnapshot* m, Rectangle area, int* scroll) {
    if (!m || !scroll) return;
    DrawRectangleRec(area, PANEL);
    float x = area.x + 16;
    float y = area.y + 10;
    float ancho = area.width - 32;
    float izquierda = ancho * 0.51f;
    float derecha_x = x + izquierda + 16;
    float derecha = ancho - izquierda - 16;

    // La ocupacion se calcula desde el mapa copiado, sin leer variables globales.
    int ocupados = 0;
    for (int i = 0; i < NUM_MARCOS; ++i) {
        if (m->marcos[i].ocupado) ++ocupados;
    }
    const char* politica = m->politica == REEMPLAZO_LRU ? "LRU" : "FIFO";
    gui_texto("MEMORIA PRINCIPAL (MMU)", x, y, 18, RAYWHITE);
    gui_texto(TextFormat("%d KB | %d KB / marco | %d marcos / PID",
              RAM_KB, TAM_PAGINA_KB, MAX_MARCOS_PROCESO), x, y + 23, 13, SUAVE);
    gui_texto(TextFormat("%s | Ocupacion: %d/%d (%.1f%%)", politica, ocupados,
              NUM_MARCOS, 100.0 * ocupados / NUM_MARCOS), x, y + 42, 15, RAYWHITE);

    DrawRectangleRec((Rectangle){x, y + 63, izquierda, 5}, BORDE);
    DrawRectangleRec((Rectangle){x, y + 63,
        izquierda * ocupados / NUM_MARCOS, 5}, (Color){84, 203, 151, 255});

    // Ocho marcos fisicos, en dos filas de cuatro, numerados 0..7.
    const float separacion = 7;
    const int columnas = 4;
    float w = (izquierda - (columnas - 1) * separacion) / columnas;
    float h = 47;
    for (int i = 0; i < NUM_MARCOS; ++i) {
        Rectangle marco = {x + (i % columnas) * (w + separacion),
            y + 76 + (i / columnas) * (h + separacion), w, h};
        dibujar_marco(&m->marcos[i], i, marco);
    }

    gui_texto(TextFormat("Hits: %d   Faults: %d   Reemplazos: %d", m->page_hits,
              m->page_faults, m->total_reemplazos), derecha_x, y, 16, RAYWHITE);
    gui_texto(TextFormat("Referencias: %d", m->total_referencias),
              derecha_x, y + 23, 13, SUAVE);
    DrawLine((int)(derecha_x - 8), (int)y, (int)(derecha_x - 8),
             (int)(area.y + area.height - 10), BORDE);
    dibujar_eventos(m, (Rectangle){derecha_x, y + 47, derecha,
                      area.height - 67}, scroll);
}
