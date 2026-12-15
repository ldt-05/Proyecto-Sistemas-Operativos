#ifndef GUI_MEM_H
#define GUI_MEM_H

#include "gui_data.h"
#include "raylib.h"

/* Dibuja exclusivamente una copia local de la MMU, sin tomar mutex.
 * desplazamiento_eventos = 0 muestra los eventos mas recientes. */
void gui_dibujar_memoria(const MmuSnapshot* memoria, Rectangle area,
                         int* desplazamiento_eventos);

#endif
