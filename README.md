# Simulador de Kernel y Gestión de Memoria Paginada (Fases I y II)

Simulador concurrente en **C11** con hilos POSIX (`pthread.h`), planificación de CPU **Round Robin (RR)** y **SRTF**, carga por lotes, paginación bajo demanda con reemplazo local **FIFO/LRU** e interfaz gráfica opcional en **Raylib**.

## Arquitectura modular

- `include/os_core.h`: PCB, estados, variables compartidas y `mutex_sistema`. El PCB conserva su responsabilidad de planificación de CPU.
- `include/scheduler.h` / `src/scheduler.c`: reloj discreto, planificación, expropiación, métricas y Gantt. En Fase II debe invocar la MMU antes de consumir cada tick y liberar marcos al finalizar un proceso.
- `include/mmu.h` / `src/mmu.c`: contrato y subsistema de memoria independiente, asociado al PCB mediante el PID. RAM de 64 KB, ocho marcos de 8 KB, máximo tres marcos por proceso y política inicial FIFO.
- `src/cli.c`: consola, validación de entradas, comandos de CPU y memoria y carga por lotes de cinco columnas.
- `src/main.c`: inicialización y cierre del simulador de consola.
- `gui/`: monitor de CPU y memoria en Raylib. `gui_data.h/.c` copia PCB, Gantt y `MmuSnapshot` bajo un único `mutex_sistema`; `gui_mem.h/.c` dibuja los marcos, ocupación, política, contadores y eventos sobre esa copia. La ventana se ejecuta en el hilo principal; no se crea un hilo adicional para la MMU.
- `tests/`: pruebas del motor y módulo provisional `mmu_stub.c`, utilizado únicamente cuando falta el núcleo real.

## Compilación y ejecución

Desde la raíz del repositorio, con GCC y soporte POSIX/pthreads:

```bash
make
./simulador_so
```

En Windows con MinGW-w64, `make` genera `simulador_so.exe`; ejecutarlo desde la terminal. En Linux/WSL/macOS se usa el binario sin extensión.

### Interfaz gráfica (opcional)

Instalar Raylib y `pkg-config` según la plataforma. Desde la raíz:

```bash
make -f gui/Makefile
./gui/simulador_gui
```

También se puede utilizar `iniciar_gui.sh` (Linux/macOS) o `iniciar_gui.bat` (Windows). La terminal conserva la CLI. La pestaña **Memoria** muestra los ocho marcos físicos, el PID/página o FREE, la política, la ocupación y los contadores de hits, faults, referencias y reemplazos. La rueda del ratón sobre el historial permite consultar eventos anteriores disponibles en el snapshot. La pestaña **Procesos** conserva la tabla de PCBs; el Gantt permanece visible en ambas. Cerrar la GUI no detiene la CLI; escribir `exit` para finalizar todo el simulador.

> Integración de Fase II: si `src/mmu.c` todavía no existe, el Makefile utiliza `tests/mmu_stub.c`. Este sustituto permite comprobar la CLI y la GUI, pero no realiza paginación real. Los valores de memoria pueden permanecer en cero y los marcos FREE. Para validar los escenarios finales debe estar integrado el núcleo de Renzo con sus hooks en el motor. Limpiar y recompilar (`make clean`, `make`, `make gui`) después de integrar.

## Comandos disponibles en `SO-Shell>`

| Comando | Descripción |
| :--- | :--- |
| `create <nombre> <burst> <tam_kb> [prio]` | Crea un PCB y registra su tabla de páginas. Burst y tamaño positivos; prioridad 1–5, por defecto 3. |
| `load <archivo>` | Carga un CSV de cinco columnas: NOMBRE, BURST, PRIORIDAD, ARRIVAL, TAM_KB. |
| `set_repl <FIFO\|LRU>` | Cambia la política de reemplazo de páginas. |
| `mem` | Muestra los ocho marcos físicos y su ocupación. |
| `pagetable <PID>` | Consulta la tabla de páginas y referencias del PID. |
| `pagefaults` | Consulta el historial y las métricas de memoria. |
| `ps` / `pcb <PID>` | Tabla de procesos / detalle del PCB. |
| `set_sched <RR\|SRTF> [q]` | Configura el planificador de CPU. |
| `set_speed <ms>` | Configura duración de tick (50–5000 ms). |
| `start` / `pause` | Inicia, reanuda o pausa el motor. |
| `gantt` / `stats` | Historial y métricas de CPU. |
| `gui` | Información para iniciar la versión gráfica. |
| `help` / `exit` | Manual de comandos / cierre del simulador. |

## Escenarios oficiales de validación (Fase II)

Ejecutar cada escenario en una sesión nueva con el núcleo MMU real. La secuencia de referencias es aleatoria, por lo que no hay conteos fijos de hits/faults ni garantía de reemplazo en cada corrida.

### Escenario 1: FIFO y RR (quantum 2)

```text
set_sched RR 2
set_speed 3000
create Proc_A 5 32 1
create Proc_B 3 16 2
pagetable 1
pagetable 2
start
```

Pausar manualmente al tick 3 (`pause`), consultar `mem` y `pagetable 1`, comprobar la correspondencia con el monitor gráfico y capturar la ventana. Reanudar con `start`; al terminar, consultar `mem`, `pagefaults`, `gantt` y `stats`. Los ocho marcos deben quedar FREE.

### Escenario 2: lotes, LRU y SRTF

```text
set_repl LRU
set_sched SRTF
set_speed 3000
load prueba_mem.txt
start
```

Pausar durante la ejecución para inspeccionar `mem`, `pagetable <PID>` (sustituir por un PID existente) y `pagefaults`. Si hay reemplazo, comprobar que la víctima local tiene la marca de último uso más antigua. Reanudar hasta finalizar y revisar las métricas. Si la cadena aleatoria no produce reemplazo, repetir con una sesión nueva. La asignación y el reemplazo se validan en la MMU, no en el renderizador.

### Pruebas del motor

```bash
make test
```

## Gestión del proyecto

Ramas de Fase II: `renzo/mmu-core` (núcleo), `luis/cli-mmu` (CLI e integración) y `juan/gui-mmu` (GUI e informe). Revisar las PR en ese orden hacia `main`. Los Issues deben reflejar el trabajo real y pasar de To Do a In Progress y a Done después de validar el criterio correspondiente. El informe técnico debe incorporar las capturas reales de ambos escenarios y la declaración de uso de IA.
