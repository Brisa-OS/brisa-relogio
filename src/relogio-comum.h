/*
 * relogio-comum.h (08/12): dados compartilhados entre o app "relogio" e o serviço "despertador".
 * Alarmes: /mnt/sd/alarmes.txt (sem a área de dados: ~/.estacao/alarmes.txt), uma linha por alarme:
 *   id<TAB>HH:MM<TAB>dias<TAB>ativo<TAB>rótulo
 *   dias = máscara (bit 0 = domingo ... bit 6 = sábado); 0 = uma vez só (desliga depois de tocar).
 * Soneca:       /tmp/relogio-soneca     "epoch<TAB>rótulo"
 * Temporizador: /tmp/relogio-timer      "epoch_fim<TAB>segundos_totais"   (pausado: "P<TAB>restantes<TAB>totais")
 * Próximo alarme (publicado pelo despertador para o lançador): /tmp/proximo-alarme "epoch<TAB>HH:MM<TAB>rótulo"
 * Configurações (estacao.conf): relogio_soneca (min, 10), relogio_lembrete (min antes dos compromissos do
 * Calendário, 10; 0 = desligado), relogio_volume_toque (% enquanto o alarme toca, 100; 23/12: chave nova, a antiga relogio_volume=70 fica ignorada).
 */
#ifndef RELOGIO_COMUM_H
#define RELOGIO_COMUM_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>

#define MAXAL 24
#define SONECA "/tmp/relogio-soneca"
#define TIMER "/tmp/relogio-timer"
#define PROXIMO "/tmp/proximo-alarme"
#define DESP_PID "/tmp/despertador.pid"
#define SOM_ALARME "/usr/share/estacao/alarme.wav"

typedef struct { int id, h, m, dias, ativo; char rot[64]; } Alarme;

static __attribute__((unused)) const char *rel_arq(const char *nome) {
    static char p[2][128]; static int k; k ^= 1;
    const char *td = getenv("RELOGIO_DIR");   /* teste (22/12): outra pasta, sem tocar nos alarmes de verdade */
    if (td && *td) snprintf(p[k], sizeof p[k], "%s/%s", td, nome);
    else if (access("/mnt/sd/lost+found", F_OK) == 0) snprintf(p[k], sizeof p[k], "/mnt/sd/%s", nome);
    else { const char *h = getenv("HOME"); snprintf(p[k], sizeof p[k], "%s/.estacao/%s", h ? h : "/root", nome); }
    return p[k];
}
static __attribute__((unused)) int le_alarmes(Alarme *al) {
    int n = 0; FILE *f = fopen(rel_arq("alarmes.txt"), "r"); char l[200];
    while (f && n < MAXAL && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0; Alarme a = {0}; char rot[64] = "";
        if (sscanf(l, "%d\t%d:%d\t%d\t%d\t%63[^\n]", &a.id, &a.h, &a.m, &a.dias, &a.ativo, rot) < 5) continue;
        snprintf(a.rot, sizeof a.rot, "%s", rot); al[n++] = a;
    }
    if (f) fclose(f);
    return n;
}
static __attribute__((unused)) int grava_alarmes(const Alarme *al, int n) {
    const char *arq = rel_arq("alarmes.txt"); char tmp[140], dir[128];
    snprintf(dir, sizeof dir, "%s", arq); char *b = strrchr(dir, '/'); if (b) { *b = 0; mkdir(dir, 0755); }
    snprintf(tmp, sizeof tmp, "%s.novo", arq);
    FILE *f = fopen(tmp, "w"); if (!f) return -1;
    for (int i = 0; i < n; i++) fprintf(f, "%d\t%02d:%02d\t%d\t%d\t%s\n", al[i].id, al[i].h, al[i].m, al[i].dias, al[i].ativo, al[i].rot);
    fflush(f); fsync(fileno(f)); fclose(f);
    return rename(tmp, arq);
}
/* próxima ocorrência do alarme depois de "depois" (epoch); 0 se desligado */
static __attribute__((unused)) time_t prox_alarme(const Alarme *a, time_t depois) {
    if (!a->ativo) return 0;
    for (int off = 0; off <= 8; off++) {
        struct tm t; time_t base = depois + off * 86400L; localtime_r(&base, &t);
        t.tm_hour = a->h; t.tm_min = a->m; t.tm_sec = 0; t.tm_isdst = -1;
        time_t e = mktime(&t);
        if (e <= depois) continue;
        if (a->dias && !(a->dias & (1 << t.tm_wday))) continue;
        return e;
    }
    return 0;
}
/* "Seg a Sex", "Todos os dias", "Fim de semana", "Uma vez", ou "Seg, Qua, Sex" */
/* textos traduzíveis (15/12): o relogio inclui o idioma.h antes deste arquivo; o despertador não (fica em português) */
#ifndef _
#define _(s) (s)
#define N_(s) (s)
#endif
static __attribute__((unused)) void dias_txt(int dias, char *o, size_t n) {
    static const char *c[] = {N_("Dom"), N_("Seg"), N_("Ter"), N_("Qua"), N_("Qui"), N_("Sex"), N_("Sáb")};
    if (!dias) { snprintf(o, n, "%s", _("Uma vez")); return; }
    if (dias == 127) { snprintf(o, n, "%s", _("Todos os dias")); return; }
    if (dias == 62) { snprintf(o, n, "%s", _("Seg a Sex")); return; }
    if (dias == 65) { snprintf(o, n, "%s", _("Fim de semana")); return; }
    o[0] = 0;
    for (int i = 0; i < 7; i++) if (dias & (1 << i)) { if (o[0]) strncat(o, ", ", n - strlen(o) - 1); strncat(o, _(c[i]), n - strlen(o) - 1); }
}
/* avisa o despertador (recalcula agora) */
static __attribute__((unused)) void avisa_despertador(void) {
    FILE *f = fopen(DESP_PID, "r"); int p = 0;
    if (f) { if (fscanf(f, "%d", &p) != 1) p = 0; fclose(f); }
    if (p > 1) kill(p, SIGHUP);
}
#endif
