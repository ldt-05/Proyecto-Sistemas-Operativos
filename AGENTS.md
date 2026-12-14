# Contexto del Proyecto: Simulador de Kernel y Gestor de Procesos (UCAB — Sistemas Operativos)

Este archivo proporciona el contexto completo de arquitectura, estado actual (Fase I completada) y especificaciones de la **Fase II (MMU — Gestión de Memoria Paginada)** para todo el equipo (Luis Terrones, Renzo Gallardo y Juan Pablo Rodriguez) y sus asistentes Antigravity.

---

## 1. Estado Actual del Repositorio (Base Fase I)

El núcleo concurrente de planificación de CPU y su interfaz gráfica ya están operativos y probados en C11 + POSIX Threads (`pthread`) + Raylib:

* `include/os_core.h`: Enum `ProcessState` (`NUEVO`, `LISTO`, `EJECUCION`, `BLOQUEADO`, `FINALIZADO`), `struct PCB` (PID, nombre, estado, ráfagas, prioridad, métricas TAT/WT/RT, `orden_listo`), variables globales compartidas y `pthread_mutex_t mutex_sistema`.
* `include/scheduler.h` y `src/scheduler.c`: Hilo Motor (`HiloMotor`), reloj discreto `clock_ticks`, algoritmos **Round Robin (`RR`)** y **SRTF** con expropiación, historial dinámico de Gantt y métricas.
* `src/cli.c`: Hilo CLI (`HiloCLI`) con tokenizador estricto (`tokenizar_linea`), conversión segura de enteros (`parse_int` con `strtol`, nunca `atoi`), comandos `create`, `load`, `ps`, `pcb`, `set_sched`, `set_speed`, `start`, `pause`, `gantt`, `stats`, `gui`, `help`, `exit`.
* `src/main.c`: Punto de entrada consola (`simulador_so`); configura UTF-8 en Windows (`SetConsoleOutputCP(CP_UTF8)`), inicializa `mutex_sistema`, lanza `HiloCLI` y `HiloMotor`, y libera recursos al salir.
* `gui/`: Bonus gráfico en **Raylib** (30 FPS, compilado con `gui/gui_main.c` en lugar de `src/main.c`). Usa el patrón Snapshot (`gui_obtener_snapshot()` en `gui/gui_data.c`) bajo `mutex_sistema`. Incluye tarjetas de estado, tabla de PCBs con scroll y Gantt de los últimos 32 ticks con nombres reales (`gui_gantt.c`).
* `tests/test_motor.c`: Batería de pruebas unitarias y de concurrencia.
* `Makefile`, `gui/Makefile`, `iniciar_gui.bat`, `iniciar_gui.sh`: Automatización multiplataforma (Linux, macOS, WSL y Windows MSYS2 UCRT64).

### Reglas Técnicas Obligatorias del Código Existente
1. **Concurrencia y Mutex:** Toda lectura o escritura sobre datos compartidos (`procesos[]`, `num_procesos`, `clock_ticks`, `simulador_activo`, estado de la MMU) debe protegerse con `pthread_mutex_lock(&mutex_sistema)` / `pthread_mutex_unlock(&mutex_sistema)`. **Nunca** mantener el mutex bloqueado durante `fgets()`, `usleep()`, ni durante el renderizado de Raylib.
2. **Liberación en retornos tempranos:** Todo `return` de error dentro de una sección crítica debe liberar `mutex_sistema` antes de salir.
3. **Validación estricta sin colapsos:** Validar sintaxis, cantidad de argumentos y rangos numéricos con `parse_int` (`strtol`) **antes** de adquirir el mutex.
4. **Cero warnings y compatibilidad Windows/POSIX:** Compilar siempre con `-std=c11 -Wall -Wextra -pthread`. Mantener `SetConsoleOutputCP(CP_UTF8)` bajo `#ifdef _WIN32` en `main.c` y `gui_main.c`.

---

## 2. Especificación de la Fase II: Unidad de Gestión de Memoria (MMU)

**Fecha límite:** Miércoles **16/12/2026** (último commit **12:00 pm**, defensa **2:00 pm**).

### 2.1. Reglas de Diseño Arquitectónico (CRÍTICO)
* **Conservar exactamente 2 hilos principales (`HiloCLI` y `HiloMotor`):** NO crear un tercer hilo para la memoria. La MMU se ejecuta **síncronamente dentro de cada tick de `HiloMotor`** antes de consumir la ráfaga del proceso `EJECUCION` (`RUNNING`).
* **Desacoplamiento / Responsabilidad Única (PCB vs. MMU):** **NO modificar `struct PCB`** en `include/os_core.h` para agregar arreglos de páginas o marcos. Crear estructuras independientes (`include/mmu.h` / `src/mmu.c`) vinculadas lógicamente a cada proceso mediante su **`PID`**.

### 2.2. Constantes Fijas de Arquitectura (Sin comandos de configuración)
* **Capacidad total de RAM:** `64 KB`
* **Tamaño de página / marco:** `8 KB` -> **`8` marcos físicos** en RAM (numerados `0` a `7`).
* **Conjunto residente por proceso:** **`3` marcos** máximo simultáneos en RAM (reemplazo **local** por PID).
* **Política de reemplazo inicial:** **`FIFO`** (cambiable en caliente con `set_repl`).
* **Cantidad de páginas lógicas del proceso:** `total_paginas = (tam_kb + 7) / 8` (equivale a `ceil(tam_kb / 8.0)`).
* **Secuencia de referencias automática:** Al crear el proceso (`create` o `load`), generar un arreglo aleatorio de longitud `burst_inicial` con enteros en `[0, total_paginas - 1]`.

### 2.3. Flujo Síncrono en Cada Tick (`HiloMotor` en `src/scheduler.c`)
Cuando hay un proceso en estado `EJECUCION`:
1. **Índice y página solicitada:** `indice = p->burst_inicial - p->burst_restante`; `pagina = ref_string[indice]`.
2. **Consulta en `PageTable` del `PID`:**
   * **Si Bit de Presencia `P == 1` (`Page Hit`):** Sumar acierto. Si la política activa es `LRU`, actualizar el tick de último acceso de esa página a `clock_ticks`.
   * **Si Bit de Presencia `P == 0` (`Page Fault`):** Sumar fallo de página:
     * Si el proceso ocupa `< 3` marcos en RAM: buscar un marco `FREE` en los 8 marcos globales, asignarlo, poner `P = 1` y registrar tick de carga/uso.
     * Si el proceso ya ocupa `3` marcos: seleccionar víctima **solo entre sus propias 3 páginas residentes** según la política activa:
       * **`FIFO`:** expulsa la página residente cargada hace más tiempo (menor `tick_carga`).
       * **`LRU`:** expulsa la página residente cuyo último acceso sea el más antiguo (menor `tick_ultimo_uso`).
     * La víctima pasa a `P = 0` (marco = `-1`), la nueva página hereda ese mismo marco físico con `P = 1`, y se registra el reemplazo en el historial cronológico.
3. **Consumir el ciclo de CPU:** Dormir `set_speed`, descontar `burst_restante--` e incrementar `clock_ticks++`.
4. **Alternancia y finalización:**
   * Si el proceso sale por Quantum (RR) o expropiación (SRTF) a `LISTO`, **conserva intactos** sus marcos físicos y tabla de páginas.
   * Cuando `burst_restante == 0` y pasa a `FINALIZADO`, la MMU **libera inmediatamente** todos los marcos asociados a ese `PID` pasándolos a `FREE`.

### 2.4. Comandos Nuevos y Extendidos en la CLI
Mantener todos los comandos de Fase I (`ps`, `pcb`, `set_sched`, `set_speed`, `start`, `pause`, `gantt`, `stats`, `gui`, `help`, `exit`) y añadir/actualizar:

1. `set_repl <FIFO|LRU>`: Cambia la política de reemplazo activa (por defecto `FIFO`). Rechazar cualquier otro valor o parámetros extra.
2. `create <nombre> <burst> <tam_kb> [prio]`: Extiende el comando existente recibiendo `tam_kb > 0` (en KB) y registrando el proceso tanto en `procesos[]` como en la MMU.
3. `load <archivo>`: Extiende el CSV de 4 a **5 columnas**: `NOMBRE, BURST, PRIORIDAD, ARRIVAL, TAM_KB` (ej. `Job_Alpha, 6, 1, 0, 40`), validando todo el archivo antes de insertar procesos (atómico) y registrando su tabla de páginas en la MMU.
4. `mem`: Imprime el mapa físico de la RAM (los 8 marcos `00..07` indicando `[PID X - Pág Y]` o `[FREE]`, política activa, conjunto residente y porcentaje `Marcos Ocupados: X / 8`).
5. `pagetable <PID>`: Valida PID existente y muestra `Tamaño`, `Total Páginas`, `Marcos usados (X/3)`, `Secuencia Generada` y la tabla (`Pág. Lógica | Marco Físico | Bit Presencia (P) | Info (Carga/Uso)`).
6. `pagefaults`: Muestra el historial cronológico (`[Tick X] PID Y (Nombre) -> Ref Pág Z : PAGE FAULT / PAGE HIT / REEMPLAZO`) y el resumen (`Total Referencias`, `Page Hits (%)`, `Page Faults (%)`, `Total Reemplazos`).

### 2.5. Escenarios Oficiales de Validación (Rúbrica)
* **Escenario 1 (Manual FIFO + RR 2):** `set_sched RR 2`, `create Proc_A 5 32 1`, `create Proc_B 3 16 2`. Verificar `pagetable 1` y `pagetable 2` antes de `start` (`P = 0` en todas, secuencias de longitud 5 y 3). Pausar en Tick 3 para inspeccionar `mem` y `pagetable 1`. Al finalizar ambos, verificar con `mem` que los 8 marcos quedan en `FREE` y revisar `pagefaults`.
* **Escenario 2 (Lote `prueba_mem.txt` + LRU + SRTF):**
  ```text
  # NOMBRE, BURST, PRIORIDAD, ARRIVAL, TAM_KB
  Job_Alpha, 6, 1, 0, 40
  Job_Beta, 4, 2, 1, 24
  Job_Gamma, 5, 1, 2, 32
  ```
  Ejecutar `set_repl LRU`, `set_sched SRTF`, `load prueba_mem.txt`, `start` y validar con `pagefaults` que los reemplazos de `Job_Alpha` (5 págs) y `Job_Gamma` (4 págs) expulsen exactamente la página con menor tick de último uso.

---

## 3. División del Trabajo por Integrante (Evitar Conflictos en Git)

Cada integrante trabaja en su propia rama partiendo de `main` y limita sus cambios a los archivos asignados:

| Integrante | Rama | Archivos de su Propiedad | Responsabilidades |
| :--- | :--- | :--- | :--- |
| **Renzo Gallardo** | `renzo/mmu-core` | `include/mmu.h` *(nuevo)*, `src/mmu.c` *(nuevo)*, `src/scheduler.c`, `tests/test_motor.c` | Estructuras desacopladas de RAM (8 marcos) y Tablas de Páginas por PID; generación aleatoria de referencias; algoritmos FIFO y LRU; historial de Hits/Faults; invocación síncrona por tick en `HiloMotor`; liberación al finalizar; API snapshot para la GUI; pruebas unitarias. |
| **Luis Terrones** | `luis/cli-mmu` | `src/cli.c`, `src/main.c`, `Makefile`, `gui/Makefile`, `iniciar_gui.bat`, `iniciar_gui.sh`, `prueba_mem.txt` | Extender `create` y `load` (5 columnas); implementar y validar `set_repl`, `mem`, `pagetable`, `pagefaults`; actualizar `help` y limpieza en `exit`; inicializar `srand`; actualizar scripts de compilación para incluir `src/mmu.c` (y `gui/gui_mem.c`); integración final y revisión de PRs. |
| **Juan Pablo Rodriguez** | `juan/gui-mmu` | `gui/gui_data.h`, `gui/gui_data.c`, `gui/gui.c`, `gui/gui_mem.h` *(nuevo)*, `gui/gui_mem.c` *(nuevo)*, `gui/gui_main.c`, `README.md` | **Bonus GUI (+1.0 pt):** ampliar `GuiSnapshot` bajo `mutex_sistema` con los 8 marcos, política, contadores Hits/Faults/Reemplazos y eventos recientes; dibujar mapa visual de los 8 marcos coloreados por PID y eventos en vivo en Raylib; gestionar tablero Kanban de Fase II en GitHub y ampliar Informe Técnico PDF con capturas y Anexo de IA. |

---

## 4. Contrato Intermodular Compartido (`include/mmu.h`)

Para que Luis y Juan trabajen en paralelo con Renzo, `include/mmu.h` debe exponer una interfaz clara (todas las funciones internas deben asumirse llamadas **con `mutex_sistema` ya tomado** cuando sea desde `cli.c`/`scheduler.c`/`gui_data.c`, o documentarlo explícitamente en la cabecera):

* Constantes: `RAM_KB 64`, `TAM_PAGINA_KB 8`, `NUM_MARCOS 8`, `MAX_MARCOS_PROCESO 3`.
* Enum `PoliticaReemplazo`: `REEMPLAZO_FIFO`, `REEMPLAZO_LRU`.
* Operaciones del ciclo de vida y ejecución:
  * `void mmu_inicializar(void);` / `void mmu_liberar_todo(void);`
  * `bool mmu_registrar_proceso(int pid, int burst, int tam_kb);`
  * `void mmu_acceder_pagina(int pid, int indice_ref, int tick_actual);`
  * `void mmu_liberar_proceso(int pid);`
  * `void mmu_set_politica(PoliticaReemplazo pol);`
* Operaciones de consulta CLI:
  * `void mmu_imprimir_mem(void);`
  * `bool mmu_imprimir_pagetable(int pid);`
  * `void mmu_imprimir_pagefaults(void);`
* Snapshot para la GUI (`gui/gui_data.c`):
  * Estructura liviana con el estado de los 8 marcos (`ocupado`, `pid`, `pagina`), política activa, `total_referencias`, `page_hits`, `page_faults`, `total_reemplazos` y los últimos eventos recientes formateados.

---

## 5. Flujo de Trabajo Git y Verificación

1. Crear rama desde `main` actualizado (`git checkout main && git pull && git checkout -b <tu-rama>`).
2. No subir archivos binarios (`.exe`, `.o`, `simulador_so`, `gui/simulador_gui`).
3. Antes de abrir Pull Request hacia `main`:
   * Compilar versión consola y versión GUI con `-std=c11 -Wall -Wextra -pthread` y comprobar **0 errores y 0 warnings**.
   * Verificar los Escenarios 1 y 2 completos sin fugas de memoria ni bloqueos de mutex.
   * Mover los Issues correspondientes en el tablero Kanban a **Done**.
