// Pruebas del motor y de la MMU con hilos reales. Incluye scheduler.c y mmu.c
// para ver su estado interno.
// Compilar: gcc tests/test_motor.c -o test_motor.exe -Wall -Wextra -pthread
#include "../src/scheduler.c"
#include "../src/mmu.c"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

PCB procesos[100];
int num_procesos = 0;
bool simulador_activo = true;
pthread_mutex_t mutex_sistema;

static int fallos = 0;

#define VERIFICAR(cond) do { \
        if (!(cond)) { printf("  FALLO (linea %d): %s\n", __LINE__, #cond); fallos++; } \
    } while (0)

// Lo que haran create y load: llenar el PCB y dejarlo en NUEVO.
static void agregar(const char* nombre, int burst, int prioridad, int llegada) {
    pthread_mutex_lock(&mutex_sistema);
    PCB* p = &procesos[num_procesos];
    memset(p, 0, sizeof(*p));
    p->pid = num_procesos + 1;
    strncpy(p->nombre, nombre, sizeof(p->nombre) - 1);
    p->estado = NUEVO;
    p->burst_inicial = burst;
    p->burst_restante = burst;
    p->prioridad = prioridad;
    p->tiempo_llegada = llegada;
    num_procesos++;
    pthread_mutex_unlock(&mutex_sistema);
}

// Tokeniza la línea y despacha al motor de la misma forma que la CLI
static bool cmd(const char* linea) {
    char buf[256];
    strncpy(buf, linea, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    printf("SO-Shell> %s\n", linea);

    char* tokens[16];
    int count = 0;
    char* tok = strtok(buf, " \t\r\n");
    while (tok != NULL && count < 16) {
        tokens[count++] = tok;
        tok = strtok(NULL, " \t\r\n");
    }
    if (count == 0) return false;

    return comando_motor(count, tokens);
}

static void reiniciar(void) {
    pthread_mutex_lock(&mutex_sistema);
    num_procesos = 0;
    clock_ticks = 0;
    actual = SIN_PROCESO;
    quantum_usado = 0;
    ticks_ocupados = 0;
    ultimo_orden = 0;
    gantt_len = 0;
    motor_corriendo = false;
    algoritmo = ALGORITMO_RR;
    quantum = 2;
    velocidad_ms = 50;
    mmu_liberar_todo();
    pthread_mutex_unlock(&mutex_sistema);
}

static bool todos_finalizados(void) {
    bool fin = true;
    pthread_mutex_lock(&mutex_sistema);
    for (int i = 0; i < num_procesos; i++) {
        if (procesos[i].estado != FINALIZADO) fin = false;
    }
    pthread_mutex_unlock(&mutex_sistema);
    return fin;
}

static void esperar_fin(void) {
    while (!todos_finalizados()) usleep(2000);
}

static int leer_reloj(void) {
    pthread_mutex_lock(&mutex_sistema);
    int t = clock_ticks;
    pthread_mutex_unlock(&mutex_sistema);
    return t;
}

static void verificar_gantt(const SegmentoGantt* esperado, int n) {
    VERIFICAR(gantt_len == n);
    for (int i = 0; i < n && i < gantt_len; i++) {
        VERIFICAR(gantt[i].indice == esperado[i].indice);
        VERIFICAR(gantt[i].inicio == esperado[i].inicio);
        VERIFICAR(gantt[i].fin == esperado[i].fin);
    }
}

static void verificar_metricas(int i, int retorno, int espera, int respuesta) {
    VERIFICAR(procesos[i].burst_restante == 0);
    VERIFICAR(procesos[i].tiempo_retorno == retorno);
    VERIFICAR(procesos[i].tiempo_espera == espera);
    VERIFICAR(procesos[i].tiempo_respuesta == respuesta);
}

static void prueba_errores(void) {
    printf("\n== Entradas invalidas: nada debe cambiar\n");
    reiniciar();
    const char* malos[] = {
        "set_sched", "set_sched FIFO", "set_sched rr", "set_sched RR 0", "set_sched RR -1",
        "set_sched RR abc", "set_sched RR 2x", "set_sched RR 2 3", "set_sched SRTF 2",
        "set_sched RR 99999999999999999999",
        "set_speed", "set_speed abc", "set_speed 49", "set_speed 5001", "set_speed -100",
        "set_speed 100 200", "set_speed 1.5",
        "start x", "pause x", "gantt x", "stats x",
    };
    for (size_t i = 0; i < sizeof(malos) / sizeof(malos[0]); i++) {
        VERIFICAR(cmd(malos[i]));
    }
    VERIFICAR(algoritmo == ALGORITMO_RR);
    VERIFICAR(quantum == 2);
    VERIFICAR(velocidad_ms == 50);
    VERIFICAR(!motor_corriendo);
    VERIFICAR(!comando_motor(1, (char*[]){"otro"}));

    cmd("set_sched RR");
    VERIFICAR(quantum == 2);
    cmd("set_sched RR 7");
    VERIFICAR(quantum == 7);
    cmd("set_speed 5000");
    VERIFICAR(velocidad_ms == 5000);
    cmd("gantt");
    cmd("stats");
    cmd("pause");
    cmd("start");
    cmd("start");
    cmd("pause");
}

static void prueba_rr_completo(void) {
    printf("\n== RR quantum 2 (escenario 1, sin cambio en caliente)\n");
    reiniciar();
    cmd("set_sched RR 2");
    agregar("P1", 5, 2, 0);
    agregar("P2", 3, 1, 0);
    agregar("P3", 2, 3, 0);
    cmd("start");
    esperar_fin();
    cmd("gantt");
    cmd("stats");
    SegmentoGantt g[] = {{0,0,2},{1,2,4},{2,4,6},{0,6,8},{1,8,9},{0,9,10}};
    verificar_gantt(g, 6);
    verificar_metricas(0, 10, 5, 0);
    verificar_metricas(1, 9, 6, 2);
    verificar_metricas(2, 6, 4, 4);
}

static void prueba_cambio_en_caliente(void) {
    printf("\n== Escenario 1: pause, set_sched SRTF y start\n");
    reiniciar();
    cmd("set_sched RR 2");
    agregar("P1", 5, 2, 0);
    agregar("P2", 3, 1, 0);
    agregar("P3", 2, 3, 0);
    cmd("start");
    while (leer_reloj() < 3) usleep(1000);
    cmd("pause");
    int congelado = leer_reloj();
    usleep(300000);  // 6 ticks de tiempo real: el reloj no debe moverse
    VERIFICAR(leer_reloj() == congelado);
    VERIFICAR(congelado == 3);
    cmd("set_sched SRTF");
    cmd("start");
    esperar_fin();
    cmd("gantt");
    cmd("stats");
    SegmentoGantt g[] = {{0,0,2},{1,2,5},{2,5,7},{0,7,10}};
    verificar_gantt(g, 4);
}

static void prueba_srtf_lote(void) {
    printf("\n== Escenario 2: SRTF por lotes\n");
    reiniciar();
    cmd("set_sched SRTF");
    agregar("Job_A", 4, 2, 0);
    agregar("Job_B", 2, 1, 1);
    agregar("Job_C", 1, 3, 3);
    cmd("start");
    esperar_fin();
    usleep(200000);  // Sin trabajo el reloj no debe seguir contando
    cmd("gantt");
    cmd("stats");
    SegmentoGantt g[] = {{0,0,1},{1,1,3},{2,3,4},{0,4,7}};
    verificar_gantt(g, 4);
    VERIFICAR(clock_ticks == 7);
    verificar_metricas(0, 7, 3, 0);
    verificar_metricas(1, 2, 0, 0);
    verificar_metricas(2, 1, 0, 0);
}

static void prueba_idle(void) {
    printf("\n== CPU ociosa antes de una llegada y create con el reloj detenido\n");
    reiniciar();
    agregar("X", 1, 3, 2);
    cmd("start");
    esperar_fin();
    usleep(100000);
    VERIFICAR(clock_ticks == 3);
    agregar("Y", 1, 3, clock_ticks);
    esperar_fin();
    cmd("gantt");
    cmd("stats");
    SegmentoGantt g[] = {{GANTT_IDLE,0,2},{0,2,3},{1,3,4}};
    verificar_gantt(g, 3);
    verificar_metricas(1, 1, 0, 0);
    VERIFICAR(ticks_ocupados == 2);
}

// Un proceso creado a mitad de un tick debe cumplir WT == TAT - burst.
static void prueba_create_a_mitad_de_tick(void) {
    printf("\n== create durante la ejecucion\n");
    reiniciar();
    agregar("A", 3, 3, 0);
    cmd("start");
    while (leer_reloj() < 1) usleep(1000);
    usleep(20000);
    agregar("B", 2, 3, leer_reloj());
    esperar_fin();
    PCB* b = &procesos[1];
    VERIFICAR(b->tiempo_espera == b->tiempo_retorno - b->burst_inicial);
}

static void prueba_tiempo_real(void) {
    printf("\n== Precision del retardo: 20 ticks a 50 ms\n");
    reiniciar();
    agregar("T", 20, 3, 0);
    long long inicio = ahora_ms();
    cmd("start");
    esperar_fin();
    long long total = ahora_ms() - inicio;
    printf("  Duracion real: %lld ms (ideal 1000)\n", total);
    VERIFICAR(total >= 950 && total <= 1400);
}

// start, pause y consultas sin parar mientras el motor corre: el resultado no debe cambiar.
static void prueba_estres(void) {
    printf("\n== Estres: CLI golpeando al motor\n");
    reiniciar();
    cmd("set_sched SRTF");
    agregar("Job_A", 4, 2, 0);
    agregar("Job_B", 2, 1, 1);
    agregar("Job_C", 1, 3, 3);
    cmd("start");
    int vueltas = 0;
    while (!todos_finalizados()) {
        cmd("pause");
        cmd("start");
        cmd("set_speed 50");
        usleep(1000);
        vueltas++;
    }
    printf("  Vueltas: %d\n", vueltas);
    SegmentoGantt g[] = {{0,0,1},{1,1,3},{2,3,4},{0,4,7}};
    verificar_gantt(g, 4);
}

static void prueba_exit_inmediato(void) {
    printf("\n== exit con un tick largo en curso\n");
    reiniciar();
    cmd("set_speed 5000");
    agregar("Largo", 100, 3, 0);
    cmd("start");
    usleep(50000);
    long long inicio = ahora_ms();
    pthread_mutex_lock(&mutex_sistema);
    simulador_activo = false;
    pthread_mutex_unlock(&mutex_sistema);
    motor_finalizar();
    VERIFICAR(ahora_ms() - inicio < 500);
    VERIFICAR(gantt == NULL);
}

// ============================== MMU (Fase II) ==============================

// Como agregar(), pero tambien registra el proceso en la MMU (lo que hacen create y load).
static void agregar_mem(const char* nombre, int burst, int prioridad, int llegada, int tam_kb) {
    agregar(nombre, burst, prioridad, llegada);
    pthread_mutex_lock(&mutex_sistema);
    VERIFICAR(mmu_registrar_proceso(num_procesos, burst, tam_kb));
    pthread_mutex_unlock(&mutex_sistema);
}

// Reemplaza la secuencia aleatoria por una fija, para poder predecir el resultado.
static void fijar_secuencia(int pid, const int* secuencia, int n) {
    pthread_mutex_lock(&mutex_sistema);
    PageTable* t = buscar_tabla(pid);
    VERIFICAR(t != NULL && t->num_referencias == n);
    if (t != NULL && t->num_referencias == n) {
        memcpy(t->referencias, secuencia, (size_t)n * sizeof(int));
    }
    pthread_mutex_unlock(&mutex_sistema);
}

static const EventoMemoria* evento_en_tick(int tick) {
    for (int i = 0; i < historial_len; i++) {
        if (historial[i].tick == tick) return &historial[i];
    }
    return NULL;
}

// Cada pagina presente apunta a un marco que dice ser suyo, y nadie pasa de 3 marcos.
static void verificar_consistencia(void) {
    int ocupados = 0;
    for (int m = 0; m < NUM_MARCOS; m++) {
        if (ram[m].ocupado) ocupados++;
    }
    int presentes = 0;
    for (int i = 0; i < num_tablas; i++) {
        int propias = 0;
        for (int pg = 0; pg < tablas[i].total_paginas; pg++) {
            const PageTableEntry* e = &tablas[i].paginas[pg];
            if (!e->presente) continue;
            propias++;
            VERIFICAR(ram[e->marco].ocupado);
            VERIFICAR(ram[e->marco].pid == tablas[i].pid);
            VERIFICAR(ram[e->marco].pagina == pg);
        }
        VERIFICAR(propias == tablas[i].marcos_usados);
        VERIFICAR(propias <= MAX_MARCOS_PROCESO);
        presentes += propias;
    }
    VERIFICAR(presentes == ocupados);
}

static bool ram_vacia(void) {
    for (int m = 0; m < NUM_MARCOS; m++) {
        if (ram[m].ocupado) return false;
    }
    return true;
}

static void prueba_mmu_registro(void) {
    printf("\n== MMU: registro, paginas y secuencia aleatoria\n");
    reiniciar();
    VERIFICAR(mmu_registrar_proceso(1, 5, 32));
    PageTable* t = buscar_tabla(1);
    VERIFICAR(t != NULL);
    VERIFICAR(t->total_paginas == 4);
    VERIFICAR(t->num_referencias == 5);
    VERIFICAR(t->marcos_usados == 0);
    for (int i = 0; i < t->total_paginas; i++) {
        VERIFICAR(!t->paginas[i].presente);
        VERIFICAR(t->paginas[i].marco == SIN_MARCO);
    }

    // Redondeo hacia arriba: 40 KB = 5 paginas, 33 KB = 5, 1 KB = 1, 16 KB = 2.
    VERIFICAR(mmu_registrar_proceso(2, 6, 40) && buscar_tabla(2)->total_paginas == 5);
    VERIFICAR(mmu_registrar_proceso(3, 3, 33) && buscar_tabla(3)->total_paginas == 5);
    VERIFICAR(mmu_registrar_proceso(4, 3, 1) && buscar_tabla(4)->total_paginas == 1);
    VERIFICAR(mmu_registrar_proceso(5, 3, 16) && buscar_tabla(5)->total_paginas == 2);

    // Toda referencia cae en [0, total_paginas - 1].
    VERIFICAR(mmu_registrar_proceso(6, 500, 24));
    PageTable* larga = buscar_tabla(6);
    bool en_rango = true;
    for (int i = 0; i < larga->num_referencias; i++) {
        if (larga->referencias[i] < 0 || larga->referencias[i] > 2) en_rango = false;
    }
    VERIFICAR(en_rango);

    VERIFICAR(!mmu_registrar_proceso(0, 5, 32));
    VERIFICAR(!mmu_registrar_proceso(7, 0, 32));
    VERIFICAR(!mmu_registrar_proceso(7, 5, 0));
    VERIFICAR(!mmu_registrar_proceso(-1, 5, 32));

    // Registrar un PID que ya existe reemplaza su tabla en vez de duplicarla.
    int antes = num_tablas;
    VERIFICAR(mmu_registrar_proceso(1, 2, 8));
    VERIFICAR(num_tablas == antes);
    VERIFICAR(buscar_tabla(1)->total_paginas == 1);

    // Accesos a un PID o indice inexistente se ignoran sin colapsar.
    mmu_acceder_pagina(99, 0, 0);
    mmu_acceder_pagina(1, 50, 0);
    mmu_acceder_pagina(1, -1, 0);
    VERIFICAR(total_referencias == 0);
}

// Secuencia [0, 1, 2, 0, 3] con 4 paginas: el quinto acceso supera los 3 marcos.
static void correr_secuencia_clasica(PoliticaReemplazo politica) {
    reiniciar();
    mmu_set_politica(politica);
    VERIFICAR(mmu_registrar_proceso(1, 5, 32));
    int secuencia[] = {0, 1, 2, 0, 3};
    memcpy(buscar_tabla(1)->referencias, secuencia, sizeof(secuencia));
    for (int i = 0; i < 5; i++) {
        mmu_acceder_pagina(1, i, i + 1);
        verificar_consistencia();
    }
}

static void prueba_fifo_vs_lru(void) {
    printf("\n== MMU: limite de 3 marcos, FIFO contra LRU\n");

    correr_secuencia_clasica(REEMPLAZO_FIFO);
    PageTable* t = buscar_tabla(1);
    VERIFICAR(total_referencias == 5);
    VERIFICAR(page_hits == 1);
    VERIFICAR(page_faults == 4);
    VERIFICAR(total_reemplazos == 1);
    VERIFICAR(t->marcos_usados == 3);
    VERIFICAR(historial[3].tipo == EVENTO_HIT);
    VERIFICAR(historial[4].tipo == EVENTO_REEMPLAZO);
    VERIFICAR(historial[4].pagina_victima == 0);    // FIFO: sale la que entro primero
    VERIFICAR(!t->paginas[0].presente);
    VERIFICAR(t->paginas[3].presente && t->paginas[3].marco == 0);  // Hereda el marco
    mmu_imprimir_pagetable(1);
    mmu_imprimir_pagefaults();

    correr_secuencia_clasica(REEMPLAZO_LRU);
    t = buscar_tabla(1);
    VERIFICAR(total_reemplazos == 1);
    VERIFICAR(historial[4].pagina_victima == 1);    // LRU: la 0 se uso en el tick 4
    VERIFICAR(t->paginas[0].presente);
    VERIFICAR(!t->paginas[1].presente);
    VERIFICAR(t->paginas[3].marco == 1);
    mmu_imprimir_pagefaults();

    mmu_liberar_proceso(1);
    VERIFICAR(ram_vacia());
    VERIFICAR(buscar_tabla(1)->marcos_usados == 0);
    VERIFICAR(buscar_tabla(1) != NULL);  // La tabla se conserva para pagetable
}

static void prueba_ram_llena(void) {
    printf("\n== MMU: RAM llena con varios procesos\n");
    reiniciar();
    int tres[] = {0, 1, 2};
    for (int pid = 1; pid <= 3; pid++) {
        VERIFICAR(mmu_registrar_proceso(pid, 3, 24));
        memcpy(buscar_tabla(pid)->referencias, tres, sizeof(tres));
    }
    int tick = 0;
    for (int i = 0; i < 3; i++) mmu_acceder_pagina(1, i, tick++);
    for (int i = 0; i < 3; i++) mmu_acceder_pagina(2, i, tick++);
    mmu_acceder_pagina(3, 0, tick++);
    mmu_acceder_pagina(3, 1, tick++);
    VERIFICAR(buscar_marco_libre() == SIN_MARCO);   // 3 + 3 + 2 = 8 marcos

    // Al proceso 3 le queda cuota pero no hay marcos: expulsa una pagina suya.
    mmu_acceder_pagina(3, 2, tick++);
    VERIFICAR(historial[historial_len - 1].tipo == EVENTO_REEMPLAZO);
    VERIFICAR(historial[historial_len - 1].pid_victima == 3);
    VERIFICAR(historial[historial_len - 1].por_ram_llena);
    verificar_consistencia();

    // Un cuarto proceso sin paginas propias: no colapsa y toma la pagina mas antigua.
    VERIFICAR(mmu_registrar_proceso(4, 1, 8));
    mmu_acceder_pagina(4, 0, tick++);
    VERIFICAR(buscar_tabla(4)->paginas[0].presente);
    VERIFICAR(historial[historial_len - 1].pid_victima == 1);
    verificar_consistencia();
    mmu_imprimir_mem();
    mmu_imprimir_pagefaults();

    // liberar_todo se puede llamar dos veces seguidas sin problema.
    mmu_liberar_todo();
    mmu_liberar_todo();
    VERIFICAR(num_tablas == 0 && historial == NULL && ram_vacia());
}

// Escenario 1 con secuencias fijas: RR 2, FIFO. A = 5 ticks, 32 KB; B = 3 ticks, 16 KB.
// Gantt: A 0-2, B 2-4, A 4-6, B 6-7, A 7-8.
static void prueba_motor_fifo_rr(void) {
    printf("\n== MMU en el motor: escenario 1 (RR 2 + FIFO)\n");
    reiniciar();
    cmd("set_sched RR 2");
    agregar_mem("Proc_A", 5, 1, 0, 32);
    agregar_mem("Proc_B", 3, 2, 0, 16);
    int sec_a[] = {0, 1, 2, 0, 3};
    int sec_b[] = {0, 1, 1};
    fijar_secuencia(1, sec_a, 5);
    fijar_secuencia(2, sec_b, 3);
    cmd("start");
    esperar_fin();

    pthread_mutex_lock(&mutex_sistema);
    mmu_imprimir_pagefaults();
    mmu_imprimir_mem();
    VERIFICAR(total_referencias == 8);
    VERIFICAR(page_hits == 2);
    VERIFICAR(page_faults == 6);
    VERIFICAR(total_reemplazos == 1);

    // En t=5, A vuelve tras ser expropiado y su pagina 0 sigue en RAM: HIT.
    const EventoMemoria* ev = evento_en_tick(5);
    VERIFICAR(ev != NULL && ev->pid == 1 && ev->tipo == EVENTO_HIT && ev->pagina == 0);
    ev = evento_en_tick(6);
    VERIFICAR(ev != NULL && ev->pid == 2 && ev->tipo == EVENTO_HIT);

    // En t=7 A pide la pagina 3 con su cuota llena: FIFO saca la pagina 0 (cargada en t=0).
    ev = evento_en_tick(7);
    VERIFICAR(ev != NULL && ev->tipo == EVENTO_REEMPLAZO && ev->pagina_victima == 0);

    // Al terminar ambos, los 8 marcos vuelven a FREE.
    VERIFICAR(ram_vacia());
    verificar_consistencia();
    pthread_mutex_unlock(&mutex_sistema);
}

// Escenario 2 con secuencias fijas: SRTF + LRU con los procesos de prueba_mem.txt.
// Gantt: Alpha 0-1, Beta 1-5, Alpha 5-10, Gamma 10-15.
static void prueba_motor_lru_srtf(void) {
    printf("\n== MMU en el motor: escenario 2 (SRTF + LRU)\n");
    reiniciar();
    cmd("set_sched SRTF");
    pthread_mutex_lock(&mutex_sistema);
    mmu_set_politica(REEMPLAZO_LRU);
    pthread_mutex_unlock(&mutex_sistema);
    agregar_mem("Job_Alpha", 6, 1, 0, 40);
    agregar_mem("Job_Beta", 4, 2, 1, 24);
    agregar_mem("Job_Gamma", 5, 1, 2, 32);
    int sec_alpha[] = {0, 1, 2, 0, 3, 4};
    int sec_beta[] = {0, 1, 2, 0};
    int sec_gamma[] = {0, 1, 2, 3, 0};
    fijar_secuencia(1, sec_alpha, 6);
    fijar_secuencia(2, sec_beta, 4);
    fijar_secuencia(3, sec_gamma, 5);
    cmd("start");
    esperar_fin();
    cmd("gantt");

    pthread_mutex_lock(&mutex_sistema);
    mmu_imprimir_pagefaults();
    VERIFICAR(total_referencias == 15);
    VERIFICAR(page_hits == 2);
    VERIFICAR(page_faults == 13);
    VERIFICAR(total_reemplazos == 4);

    // Alpha: t8 pide la 3; uso 0 -> t7, 1 -> t5, 2 -> t6. LRU saca la 1 (FIFO sacaria la 0).
    const EventoMemoria* ev = evento_en_tick(8);
    VERIFICAR(ev != NULL && ev->pid == 1 && ev->pagina_victima == 1);
    // t9 pide la 4; uso 0 -> t7, 2 -> t6, 3 -> t8. LRU saca la 2.
    ev = evento_en_tick(9);
    VERIFICAR(ev != NULL && ev->pid == 1 && ev->pagina_victima == 2);
    // Gamma: t13 pide la 3 y sale la 0 (uso t10); t14 pide la 0 y sale la 1 (uso t11).
    ev = evento_en_tick(13);
    VERIFICAR(ev != NULL && ev->pid == 3 && ev->pagina_victima == 0);
    ev = evento_en_tick(14);
    VERIFICAR(ev != NULL && ev->pid == 3 && ev->pagina_victima == 1);

    VERIFICAR(ram_vacia());
    pthread_mutex_unlock(&mutex_sistema);
}

int main(void) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    pthread_mutex_init(&mutex_sistema, NULL);
    mmu_inicializar();
    motor_iniciar();

    prueba_errores();
    prueba_rr_completo();
    prueba_cambio_en_caliente();
    prueba_srtf_lote();
    prueba_idle();
    prueba_create_a_mitad_de_tick();
    prueba_tiempo_real();
    prueba_estres();
    prueba_mmu_registro();
    prueba_fifo_vs_lru();
    prueba_ram_llena();
    prueba_motor_fifo_rr();
    prueba_motor_lru_srtf();
    prueba_exit_inmediato();
    mmu_liberar_todo();

    pthread_mutex_destroy(&mutex_sistema);
    printf("\n%s (%d fallos)\n", fallos ? "HAY FALLOS" : "TODO OK", fallos);
    return fallos != 0;
}
