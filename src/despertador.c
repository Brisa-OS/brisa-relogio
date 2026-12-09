/*
 * despertador (08/12): serviço do app Relógio. Toca alarmes, soneca e temporizador mesmo com o app fechado, e
 * avisa os compromissos do Calendário (se instalado) N minutos antes (relogio_lembrete, padrão 10).
 * Leve: dorme até o próximo evento (no máximo 60 s, para seguir acertos do relógio); SIGHUP = recalcular agora.
 * Uma instância só (flock em /tmp/despertador.lock); quem inicia é o lançador (no início e a cada SIGHUP), se o
 * app estiver instalado. Sai sozinho se o app for removido. Ao disparar: "relogio --toque TIPO RÓTULO HORA".
 * Publica o próximo alarme em /tmp/proximo-alarme (o lançador mostra na tela inicial).
 */
#include <fcntl.h>
#include <sys/file.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <errno.h>
#include "relogio-comum.h"

#ifndef REL_BIN
#define REL_BIN "/usr/bin/relogio"
#define CAL_BIN "/usr/bin/calendario"
#endif
static volatile sig_atomic_t acordar;
static void ao_hup(int s) { (void)s; acordar = 1; }

static int conf_int(const char *k, int padrao) {
    const char *arq = access("/mnt/sd/lost+found", F_OK) == 0 ? "/mnt/sd/estacao.conf" : "/tmp/estacao.conf";
    FILE *f = fopen(arq, "r"); char l[256]; int v = padrao; size_t n = strlen(k);
    while (f && fgets(l, sizeof l, f)) if (!strncmp(l, k, n) && l[n] == '=') v = atoi(l + n + 1);
    if (f) fclose(f);
    return v;
}
static void dispara(const char *tipo, const char *rot, const char *hora) {
    printf("%ld dispara %s [%s] %s\n", (long)time(NULL), tipo, rot, hora); fflush(stdout);
    pid_t p = fork();
    if (p == 0) {
        setsid(); if (fork() > 0) _exit(0);
        if (!getenv("DISPLAY")) setenv("DISPLAY", ":0", 1);
        execlp("relogio", "relogio", "--toque", tipo, rot, hora, (char *)NULL); _exit(127);
    }
    if (p > 0) while (waitpid(p, NULL, 0) < 0 && errno == EINTR) ;   /* o filho sai na hora (fork duplo) */
}
/* lê "epoch<TAB>resto" de um arquivo de estado; devolve 0 se não houver */
static time_t le_epoch(const char *arq, char *resto, size_t n) {
    FILE *f = fopen(arq, "r"); char l[160]; time_t e = 0; if (resto) resto[0] = 0;
    if (f) { if (fgets(l, sizeof l, f)) { l[strcspn(l, "\r\n")] = 0; if (l[0] != 'P') { e = atol(l); char *t = strchr(l, '\t'); if (t && resto) snprintf(resto, n, "%s", t + 1); } } fclose(f); }
    return e;
}
/* compromissos com hora do Calendário: chama f(epoch_do_compromisso, hora, texto) para hoje e amanhã */
static void percorre_calendario(time_t agora, void (*f)(time_t, const char *, const char *, void *), void *u) {
    FILE *c = fopen(rel_arq("calendario.txt"), "r"); char l[256];
    while (c && fgets(l, sizeof l, c)) {
        int a, m, dd, hh, mi; char txt[128] = "";
        if (sscanf(l, "%d-%d-%d\t%d:%d\t%127[^\n]", &a, &m, &dd, &hh, &mi, txt) < 5) continue;   /* "--:--" não casa */
        struct tm t = {0}; t.tm_year = a - 1900; t.tm_mon = m - 1; t.tm_mday = dd; t.tm_hour = hh; t.tm_min = mi; t.tm_isdst = -1;
        time_t e = mktime(&t);
        if (e < agora - 86400 || e > agora + 2 * 86400) continue;
        char h[8]; snprintf(h, sizeof h, "%02d:%02d", hh, mi);
        f(e, h, txt, u);
    }
    if (c) fclose(c);
}
typedef struct { time_t ult, agora, prox; int lem; } Ctx;
static void cal_dispara(time_t e, const char *h, const char *txt, void *u) {
    Ctx *c = u; time_t aviso = e - c->lem * 60L;
    if (aviso > c->ult && aviso <= c->agora) dispara("lembrete", txt, h);
    if (aviso > c->agora && (!c->prox || aviso < c->prox)) c->prox = aviso;
}
int main(void) {
    int fd = open("/tmp/despertador.lock", O_CREAT | O_RDWR, 0644);
    if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) < 0) return 0;   /* já está rodando */
    FILE *pf = fopen(DESP_PID, "w"); if (pf) { fprintf(pf, "%d\n", (int)getpid()); fclose(pf); }
    struct sigaction sa = {0}; sa.sa_handler = ao_hup; sigaction(SIGHUP, &sa, NULL);   /* sem SA_RESTART: acorda o select */
    signal(SIGPIPE, SIG_IGN);
    time_t ult = time(NULL); char pub_ant[160] = "";
    for (;;) {
        if (access(REL_BIN, X_OK)) { unlink(PROXIMO); unlink(DESP_PID); return 0; }   /* app removido */
        time_t agora = time(NULL);
        if (agora < ult || agora - ult > 180) ult = agora - 1;   /* relógio acertado: não dispara um monte de uma vez */
        Ctx c = {ult, agora, 0, conf_int("relogio_lembrete", 10)};
        /* alarmes */
        Alarme al[MAXAL]; int n = le_alarmes(al), mudou = 0;
        time_t prox_al = 0; int prox_i = -1;
        for (int i = 0; i < n; i++) {
            time_t e = prox_alarme(&al[i], ult);
            if (e && e <= agora) {
                char h[8]; snprintf(h, sizeof h, "%02d:%02d", al[i].h, al[i].m);
                dispara("alarme", al[i].rot[0] ? al[i].rot : "Alarme", h);
                if (!al[i].dias) { al[i].ativo = 0; mudou = 1; }   /* "uma vez": desliga */
            }
            time_t px = prox_alarme(&al[i], agora);
            if (px && (!prox_al || px < prox_al)) { prox_al = px; prox_i = i; }
        }
        if (mudou) grava_alarmes(al, n);
        /* soneca */
        char rot[128]; time_t es = le_epoch(SONECA, rot, sizeof rot);
        if (es && es <= agora) { unlink(SONECA); time_t t0 = time(NULL); struct tm tm; localtime_r(&t0, &tm);
            char h[8]; snprintf(h, sizeof h, "%02d:%02d", tm.tm_hour, tm.tm_min); dispara("alarme", rot[0] ? rot : "Alarme", h); es = 0; }
        /* temporizador */
        time_t et = le_epoch(TIMER, NULL, 0);
        if (et && et <= agora) { unlink(TIMER); dispara("timer", "Temporizador", ""); et = 0; }
        /* lembretes do Calendário (só com o app instalado) */
        if (c.lem > 0 && access(CAL_BIN, X_OK) == 0) percorre_calendario(agora, cal_dispara, &c);
        /* próximo evento: para dormir e para o lançador */
        time_t prox = prox_al;
        if (es && (!prox || es < prox)) prox = es;
        if (et && (!prox || et < prox)) prox = et;
        if (c.prox && (!prox || c.prox < prox)) prox = c.prox;
        char pub[160] = "";
        if (es && (!prox_al || es < prox_al)) { struct tm tm; localtime_r(&es, &tm); snprintf(pub, sizeof pub, "%ld\t%02d:%02d\tSoneca", (long)es, tm.tm_hour, tm.tm_min); }
        else if (prox_i >= 0) snprintf(pub, sizeof pub, "%ld\t%02d:%02d\t%s", (long)prox_al, al[prox_i].h, al[prox_i].m, al[prox_i].rot);
        if (strcmp(pub, pub_ant)) {
            snprintf(pub_ant, sizeof pub_ant, "%s", pub);
            if (pub[0]) { FILE *f = fopen(PROXIMO ".novo", "w"); if (f) { fprintf(f, "%s\n", pub); fclose(f); rename(PROXIMO ".novo", PROXIMO); } }
            else unlink(PROXIMO);
        }
        ult = agora;
        long espera = prox ? (long)(prox - time(NULL)) : 60; if (espera > 60) espera = 60; if (espera < 1) espera = 1;
        struct timeval tv = {espera, 0}; acordar = 0;
        select(0, NULL, NULL, NULL, &tv);   /* SIGHUP interrompe */
    }
}
