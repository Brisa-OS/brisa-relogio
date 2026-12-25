/*
 * relogio 1.0 (08/12): app Relógio da Estação A13 (Xlib + cairo, toque, visual da Loja 3.0). App da loja.
 * Abas: Alarmes, Cronômetro, Temporizador, Ajustes. Quem toca com o app fechado é o serviço "despertador"
 * (relogio-comum.h descreve os arquivos). Integração:
 *  - Calendário instalado: compromissos com hora avisam N min antes (Ajustes → Lembretes); a aba Alarmes mostra
 *    o próximo compromisso, com atalho para o Calendário;
 *  - lançador: hora → Relógio, data → Calendário; o próximo alarme aparece embaixo da data.
 * Modo toque: "relogio --toque alarme|timer|lembrete RÓTULO HORA" = tela do alarme tocando (acende a tela,
 * som em laço até Parar/Soneca; lembrete toca 2 vezes).
 * Pré-visualização sem X: REL_PNG=saida.png [REL_ABA=n] [REL_FORM=1] [REL_TOQUE=tipo].
 * 1.2 (23/12, docs/13 SI1/SI4): o alarme toca em laço até Parar/Soneca por no máximo 10 min (REL_LIMITE, teste), para o
 * som e devolve o volume no SIGTERM, nunca grava o volume lembrado e registra cada aplay em /tmp/relogio-toque.log
 * (REL_LOG; REL_SOM troca o som, teste). O despertador toca o alarme perdido há até 10 min (tablet ligando).
 * 1.3 (23/12, retorno do Alan): o alarme sobe o volume para 100% (relogio_volume_toque) só enquanto toca, pelo "volume temp"
 * (sem gravar o lembrado), e volta ao anterior ao Parar/Soneca; o som é um laço contínuo: um aplay só, alimentado por
 * cano, sem buraco entre as repetições (antes ~0,8 s de silêncio a cada repetição).
 * 1.1 (15/12): textos traduzíveis (idioma.h; docs/19-idiomas.md); os rótulos "Alarme"/"Temporizador" que o
 * despertador manda também são traduzidos aqui (o despertador fica sem catálogo).
 */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <cairo/cairo.h>
#include <cairo/cairo-xlib.h>
#include <math.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <errno.h>
#include "estacao.h"
#include "idioma.h"
#include "relogio-comum.h"

#define ESQ (W < 600 ? 72 : 200)   /* F6: retrato = coluna só com ícones (antes 200 px deixavam 244 para o conteúdo) */
#define CAT_H 44
#define CRON "/tmp/relogio-cron"
static Display *d; static Window win; static int W = 800, H = 414, scr;
static cairo_surface_t *sup; static cairo_t *cr;
static int aba, rol, rol_max; static char aviso[120];
static const char *ABAS[] = {N_("Alarmes"), N_("Cronômetro"), N_("Temporizador"), N_("Ajustes")};
static const char *ABA_ICO[] = {"sino", "cronometro", "ampulheta", "engrenagem"};
static const char *ABA_COR[] = {"#e07a2e", "#2d6cdf", "#8b5cf6", "#5b7894"};
static const char *ABA_DESC[] = {N_("Despertar e lembrar, mesmo com o app fechado"), N_("Marque tempos e voltas"),
                                 N_("Contagem regressiva com aviso"), N_("Soneca, volume e lembretes do Calendário")};
#define NABAS 4
static Alarme al[MAXAL]; static int nal;

static long long agora_ms(void) { struct timeval t; gettimeofday(&t, NULL); return t.tv_sec * 1000LL + t.tv_usec / 1000; }
static int tem_cal(void) { return access("/usr/bin/calendario", X_OK) == 0; }

/* ---------- layout em cartões (igual às Configurações 2.0) ---------- */
/* F6: linhas crescem com o texto acima de 100% */
static double fk(void) { return EST_FONTE > 1 ? EST_FONTE : 1; }
#define LH (58 * fk())
static double Y, G0, FIM; static int GI;
static double X0(void) { return ESQ + 18; }
static double CW(void) { return W - ESQ - 36; }
static double XD(void) { return X0() + CW() - 14; }
static void cabecalho(const char *botao, int id_botao) {
    est_cor(cr, ABA_COR[aba], 1); est_ret(cr, X0(), Y + 10, 42, 42, 12); cairo_fill(cr);
    est_glifo(cr, ABA_ICO[aba], X0() + 21, Y + 31, 24, "#ffffff", 1);
    double tw = botao ? CW() - 200 : CW() - 60;
    double bw = CW() < 460 ? 112 : 136;
    if (botao) tw = CW() - 56 - bw - 8;
    double k = fk();
    est_cor(cr, T.texto, 1); est_texto(cr, _(ABAS[aba]), X0() + 56, Y + 29 * k, 19, 1, 0, tw);
    est_cor(cr, T.texto2, 1); est_texto(cr, _(ABA_DESC[aba]), X0() + 56, Y + 48 * k, 12, 0, 0, tw);
    if (botao) { double bx = XD() + 14 - bw; est_pilula(cr, bx, Y + 13, bw, 38, botao, T.ok, 0, 13.5); zona(bx - 4, Y + 6, bw + 8, 52, id_botao); }
    Y += 68 * k;
}
static void grupo(const char *t, int n, double lh) {
    if (t) { est_cor(cr, T.texto2, 1); est_texto(cr, t, X0() + 6, Y + 14, 11.5, 1, 0, CW()); Y += 22; }
    est_cartao(cr, X0(), Y, CW(), (n < 1 ? 1 : n) * lh, 0); G0 = Y; GI = 0; Y += (n < 1 ? 1 : n) * lh + 16; if (Y > FIM) FIM = Y;
}
static double linha(const char *t, const char *sub, double lh) {
    double ry = G0 + GI * lh;
    if (GI > 0) { est_cor(cr, T.texto2, 0.18); cairo_rectangle(cr, X0() + 16, ry, CW() - 32, 1); cairo_fill(cr); }
    GI++;
    double k = fk();
    if (t) { est_cor(cr, T.texto, 1); est_texto(cr, t, X0() + 18, ry + (sub ? 25 * k : lh / 2 + 5 * k), 14.5, 1, 0, CW() - 250);
             if (sub) { est_cor(cr, T.texto2, 1); est_texto(cr, sub, X0() + 18, ry + 44 * k, 11.5, 0, 0, CW() - 250); } }
    return ry;
}
static void passo(double cx, double cy, int mais, int id) {   /* botão redondo − / + */
    est_cor(cr, T.destaque, 1); cairo_arc(cr, cx, cy, 17, 0, 2 * M_PI); cairo_fill(cr);
    est_cor(cr, "#ffffff", 1); cairo_set_line_width(cr, 2.8); cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, cx - 6.5, cy); cairo_line_to(cr, cx + 6.5, cy); if (mais) { cairo_move_to(cr, cx, cy - 6.5); cairo_line_to(cr, cx, cy + 6.5); }
    cairo_stroke(cr); zona(cx - 25, cy - 25, 50, 50, id);
}
static void controle(double ry, const char *val, int id_menos, int id_mais, double sw) {
    if (sw > CW() - 150) sw = CW() - 150;   /* F6: retrato estreito */
    double x = XD() - sw, cy = ry + LH / 2;
    est_cor(cr, T.escuro ? "#0e151d" : "#e6eef6", 1); est_ret(cr, x, cy - 19, sw, 38, 19); cairo_fill(cr);
    passo(x + 19, cy, 0, id_menos); passo(XD() - 19, cy, 1, id_mais);
    est_cor(cr, T.texto, 1); est_texto(cr, val, x + sw / 2, cy + 5, 14, 1, 1, sw - 84);
}
static void chave(double x, double cy, int lig, int id) {
    est_cor(cr, lig ? T.ok : (T.escuro ? "#4a5d72" : "#b8c6d4"), 1); est_ret(cr, x, cy - 16, 54, 32, 16); cairo_fill(cr);
    est_cor(cr, "#000000", 0.15); cairo_arc(cr, lig ? x + 38 : x + 16, cy + 1.5, 12.5, 0, 2 * M_PI); cairo_fill(cr);
    est_cor(cr, "#ffffff", 1); cairo_arc(cr, lig ? x + 38 : x + 16, cy, 12.5, 0, 2 * M_PI); cairo_fill(cr);
    zona(x - 20, cy - 28, 90, 56, id);
}
static void botoes(int n, const char **rot, const char **cor, const int *contorno, const int *id) {
    double gap = 12, bw = (CW() - gap * (n - 1)) / n;
    for (int i = 0; i < n; i++) { double x = X0() + i * (bw + gap); est_pilula(cr, x, Y, bw, 46, rot[i], cor[i], contorno[i], 15); zona(x, Y - 4, bw, 54, id[i]); }
    Y += 60; if (Y > FIM) FIM = Y;
}
static void fmt_dur(long s, char *o, size_t n) {   /* "em 9 h 05 min" */
    if (s < 60) snprintf(o, n, "%s", _("em menos de 1 min"));
    else if (s < 3600) snprintf(o, n, _("em %ld min"), s / 60);
    else if (s < 86400) snprintf(o, n, _("em %ld h %02ld min"), s / 3600, (s % 3600) / 60);
    else snprintf(o, n, _n("em %ld dia", "em %ld dias", s / 86400), s / 86400);
}

/* ---------- Alarmes ---------- */
static int form, f_idx, f_h, f_m, f_dias; static char f_rot[64];
static int cmp_al(const void *x, const void *y) { const Alarme *a = x, *b = y; return (a->h * 60 + a->m) - (b->h * 60 + b->m); }
static void carrega_alarmes(void) { nal = le_alarmes(al); qsort(al, nal, sizeof(Alarme), cmp_al); }
static void salva_alarmes(void) { if (grava_alarmes(al, nal)) snprintf(aviso, sizeof aviso, _("Não consegui gravar os alarmes.")); avisa_despertador(); }
/* próximo compromisso com hora (Calendário) a partir de agora */
static int prox_compromisso(char *o, size_t n) {
    FILE *c = fopen(rel_arq("calendario.txt"), "r"); char l[256]; time_t agora = time(NULL), melhor = 0; o[0] = 0;
    while (c && fgets(l, sizeof l, c)) {
        int a, m, dd, hh, mi; char txt[128] = "";
        if (sscanf(l, "%d-%d-%d\t%d:%d\t%127[^\n]", &a, &m, &dd, &hh, &mi, txt) < 5) continue;
        struct tm t = {0}; t.tm_year = a - 1900; t.tm_mon = m - 1; t.tm_mday = dd; t.tm_hour = hh; t.tm_min = mi; t.tm_isdst = -1;
        time_t e = mktime(&t); if (e <= agora || (melhor && e >= melhor)) continue;
        melhor = e; struct tm h; localtime_r(&agora, &h);
        const char *q = (t.tm_yday == h.tm_yday && t.tm_year == h.tm_year) ? _("hoje") : (e - agora < 2 * 86400 && t.tm_yday == (h.tm_yday + 1) % 366) ? _("amanhã") : NULL;
        if (q) snprintf(o, n, "%s %02d:%02d · %s", q, hh, mi, txt); else snprintf(o, n, "%02d/%02d %02d:%02d · %s", dd, m, hh, mi, txt);
    }
    if (c) fclose(c);
    return melhor != 0;
}
static void aba_alarmes(void) {
    cabecalho(_("+ Novo alarme"), 10);
    int lem = conf_le_int("relogio_lembrete", 10);
    if (tem_cal()) {
        char pc[160]; int tem = prox_compromisso(pc, sizeof pc);
        est_cartao(cr, X0(), Y, CW(), 58 * fk(), 0);
        est_cor(cr, "#d94f4f", 1); est_ret(cr, X0() + 14, Y + 13, 32, 32, 9); cairo_fill(cr);
        est_glifo(cr, "calendario", X0() + 30, Y + 30, 20, "#ffffff", 1);
        est_cor(cr, T.texto, 1); est_texto(cr, tem ? pc : _("Nenhum compromisso com hora pela frente"), X0() + 58, Y + 25 * fk(), 13.5, 1, 0, CW() - 200);
        char s[80]; if (lem > 0) snprintf(s, sizeof s, _("Calendário · aviso %d min antes"), lem); else snprintf(s, sizeof s, _("Calendário · lembretes desligados (Ajustes)"));
        est_cor(cr, T.texto2, 1); est_texto(cr, s, X0() + 58, Y + 44 * fk(), 11.5, 0, 0, CW() - 200);
        double bx = XD() - 118; est_pilula(cr, bx, Y + 11, 118, 36, _("Calendário"), "#d94f4f", 1, 13); zona(bx - 4, Y + 4, 126, 50, 11);
        Y += 72 + 58 * (fk() - 1);
    }
    if (!nal) {
        double cx = X0() + CW() / 2, cy = Y + 70;
        est_cor(cr, T.texto2, 0.18); cairo_arc(cr, cx, cy, 34, 0, 2 * M_PI); cairo_fill(cr);
        est_glifo(cr, "sino", cx, cy, 32, T.texto2, 0.9);
        est_cor(cr, T.texto, 1); est_texto(cr, _("Nenhum alarme."), cx, cy + 62, 14, 1, 1, CW() - 20);
        est_cor(cr, T.texto2, 1); est_texto_caixa(cr, _("Toque em \"+ Novo alarme\"."), X0() + 10, cy + 84 - 12 * EST_FONTE * 0.95, CW() - 20, 12, 0, 2, 1);
        Y = cy + 100; if (Y > FIM) FIM = Y; return;
    }
    time_t agora = time(NULL);
    for (int i = 0; i < nal; i++) {
        Alarme *a = &al[i]; double ch = 76 * fk();
        est_cartao(cr, X0(), Y, CW(), ch, 0);
        char t[16]; snprintf(t, sizeof t, "%02d:%02d", a->h, a->m);
        est_cor(cr, T.texto, a->ativo ? 1 : 0.4); double tw = est_texto(cr, t, X0() + 18, Y + 49, 32, 1, 0, 0);
        char dt[64], s[140]; dias_txt(a->dias, dt, sizeof dt);
        est_cor(cr, T.texto, a->ativo ? 1 : 0.5); est_texto(cr, a->rot[0] ? a->rot : _("Alarme"), X0() + 36 + tw, Y + 32, 14, 1, 0, CW() - tw - 150);
        if (a->ativo) { char em[40]; fmt_dur((long)(prox_alarme(a, agora) - agora), em, sizeof em); snprintf(s, sizeof s, "%s · %s", dt, em); }
        else snprintf(s, sizeof s, _("%s · desligado"), dt);
        est_cor(cr, a->ativo ? T.ok : T.texto2, 1); est_texto(cr, s, X0() + 36 + tw, Y + 52, 12, 0, 0, CW() - tw - 150);
        zona(X0(), Y, CW() - 90, ch, 200 + i);
        chave(XD() - 54, Y + ch / 2, a->ativo, 100 + i);
        Y += ch + 10; if (Y > FIM) FIM = Y;
    }
}
static void abre_form(int idx) {
    form = 1; f_idx = idx;
    if (idx >= 0) { f_h = al[idx].h; f_m = al[idx].m; f_dias = al[idx].dias; snprintf(f_rot, sizeof f_rot, "%s", al[idx].rot); }
    else { f_h = 7; f_m = 0; f_dias = 62; f_rot[0] = 0; }
}
static void desenha_form(void) {
    est_cor(cr, "#000000", 0.5); cairo_paint(cr); zonas_limpa();
    if (est_tlog_ok) est_tlog(cr, "⧉camada", 0, 0, 0, 0, 0, 0, 0);   /* texto-apps: o formulário cobre a aba */
    int rt = W < 600;   /* F6: retrato = −1/+1 min e os atalhos dos dias em fileiras próprias */
    double fx = rt ? 12 : 30, fw = W - 2 * fx, fy = 8, fh = 322 + (rt ? 92 : 0);
    est_cartao(cr, fx, fy, fw, fh, 0);
    est_cor(cr, T.texto, 1); est_texto(cr, f_idx >= 0 ? _("Editar alarme") : _("Novo alarme"), fx + 20, fy + 30, 16, 1, 0, 0);
    /* nome (no alto: o teclado virtual fica embaixo) */
    est_cor(cr, T.escuro ? "#0e151d" : "#eef3f8", 1); est_ret(cr, fx + 20, fy + 44, fw - 40, 40, 10); cairo_fill(cr); zona(fx + 20, fy + 44, fw - 40, 40, 23);
    char v[90]; snprintf(v, sizeof v, "%s▏", f_rot);
    est_cor(cr, f_rot[0] ? T.texto : T.texto2, 1); est_texto(cr, f_rot[0] ? v : "▏Nome (ex.: Trabalho, Remédio)", fx + 32, fy + 70, 14, 0, 0, fw - 64);
    /* hora grande com − + dos dois lados */
    double cx = fx + fw / 2, cy = fy + 128; char t[8]; snprintf(t, sizeof t, "%02d:%02d", f_h, f_m);
    est_cor(cr, T.texto, 1); est_texto(cr, t, cx, cy + 17, 50, 1, 1, 0);
    est_cor(cr, T.texto2, 1); est_texto(cr, _("hora"), cx - 170, cy - 26, 11, 1, 1, 0); est_texto(cr, _("minuto"), cx + 170, cy - 26, 11, 1, 1, 0);
    passo(cx - 200, cy, 0, 30); passo(cx - 140, cy, 1, 31); passo(cx + 140, cy, 0, 32); passo(cx + 200, cy, 1, 33);
    if (rt) {
        est_pilula(cr, cx - 92, cy + 52, 84, 36, _("−1 min"), T.destaque, 1, 11.5); zona(cx - 96, cy + 48, 92, 44, 34);
        est_pilula(cr, cx + 8, cy + 52, 84, 36, _("+1 min"), T.destaque, 1, 11.5); zona(cx + 4, cy + 48, 92, 44, 35);
    } else {
        est_pilula(cr, cx + 236, cy - 32, 76, 28, _("−1 min"), T.destaque, 1, 11.5); zona(cx + 232, cy - 36, 84, 34, 34);
        est_pilula(cr, cx + 236, cy + 4, 76, 28, _("+1 min"), T.destaque, 1, 11.5); zona(cx + 232, cy + 2, 84, 34, 35);
    }
    est_cor(cr, T.texto2, 1); est_texto(cr, "−/+ 1 h", cx - 170, cy + 36, 10.5, 0, 1, 100); est_texto(cr, "−/+ 5 min", cx + 170, cy + 36, 10.5, 0, 1, 100);
    /* dias */
    static const char *L_PT[] = {"D", "S", "T", "Q", "Q", "S", "S"}, *L_EN[] = {"S", "M", "T", "W", "T", "F", "S"};
    const char **L = strcmp(idioma_atual(), "en") ? L_PT : L_EN;   /* iniciais repetidas: não dá para traduzir pela chave */
    double dy = fy + 206 + (rt ? 46 : 0);
    for (int i = 0; i < 7; i++) {
        double x = fx + 38 + i * 46; int on = f_dias & (1 << i);
        est_cor(cr, on ? T.destaque : T.texto2, on ? 1 : 0.15); cairo_arc(cr, x, dy, 19, 0, 2 * M_PI); cairo_fill(cr);
        est_cor(cr, on ? "#ffffff" : T.texto, 1); est_texto(cr, L[i], x, dy + 5, 13, 1, 1, 0); zona(x - 23, dy - 24, 46, 48, 40 + i);
    }
    const char *chip[] = {_("Seg a Sex"), _("Todos"), _("Uma vez")}; int cv[] = {62, 127, 0};
    double cw3 = rt ? (fw - 40 - 16) / 3 : 102, cx3 = rt ? fx + 20 : fx + 370, cy3 = rt ? dy + 46 : dy;
    for (int i = 0; i < 3; i++) { double x = cx3 + i * (cw3 + (rt ? 8 : 10)); est_pilula(cr, x, cy3 - 17, cw3, 34, chip[i], "#5b7894", f_dias != cv[i], 12); zona(x - 4, cy3 - 24, cw3 + 8, 48, 47 + i); }
    char dt[64]; dias_txt(f_dias, dt, sizeof dt); est_cor(cr, T.texto2, 1); est_texto(cr, dt, fx + 20, cy3 + 38, 11.5, 0, 0, fw - 40);
    /* botões */
    double by = fy + fh - 56;
    double be = 130, bc = 140, bs = 150, xc = fx + fw - 330, xs = fx + fw - 170;
    if (rt) { be = bc = bs = (fw - 40 - 24) / 3; xs = fx + fw - 20 - bs; xc = f_idx >= 0 ? xs - 12 - bc : xs - 12 - bc; }   /* retrato: o Excluir encostava no Cancelar */
    if (f_idx >= 0) { est_pilula(cr, fx + 20, by, be, 42, _("Excluir"), T.perigo, 1, 14); zona(fx + 16, by - 4, be + 8, 50, 50); }
    est_pilula(cr, xc, by, bc, 42, _("Cancelar"), T.texto2, 1, 14); zona(xc - 4, by - 4, bc + 8, 50, 51);
    est_pilula(cr, xs, by, bs, 42, _("Salvar"), T.ok, 0, 14); zona(xs - 4, by - 4, bs + 8, 50, 52);
}

/* ---------- Cronômetro ---------- */
static int c_est; static long long c_ini, c_acum, c_volta[60]; static int nvoltas;
static void cron_le(void) {
    FILE *f = fopen(CRON, "r"); c_est = 0; c_ini = c_acum = 0; nvoltas = 0;
    if (!f) return;
    if (fscanf(f, "%d %lld %lld", &c_est, &c_ini, &c_acum) != 3) c_est = 0;
    while (nvoltas < 60 && fscanf(f, "%lld", &c_volta[nvoltas]) == 1) nvoltas++;
    fclose(f);
}
static void cron_grava(void) {
    FILE *f = fopen(CRON, "w"); if (!f) return;
    fprintf(f, "%d %lld %lld\n", c_est, c_ini, c_acum); for (int i = 0; i < nvoltas; i++) fprintf(f, "%lld\n", c_volta[i]); fclose(f);
}
static long long cron_total(void) { return c_acum + (c_est == 1 ? agora_ms() - c_ini : 0); }
static void fmt_ms(long long ms, char *o, size_t n) {
    long long s = ms / 1000; int dec = (int)(ms % 1000) / 100;
    if (s >= 3600) snprintf(o, n, "%lld:%02lld:%02lld.%d", s / 3600, (s % 3600) / 60, s % 60, dec);
    else snprintf(o, n, "%02lld:%02lld.%d", s / 60, s % 60, dec);
}
static void aba_cronometro(void) {
    cabecalho(NULL, 0);
    est_cartao(cr, X0(), Y, CW(), 112, 0);
    char t[32]; fmt_ms(cron_total(), t, sizeof t);
    EST_TEXTO_RESPONSIVO = 0;   /* número grande: só encolhe (nada de "…") */
    est_cor(cr, c_est == 2 ? "#e0a32e" : T.texto, 1); est_texto(cr, t, X0() + CW() / 2, Y + 76, 58, 1, 1, CW() - 30);
    EST_TEXTO_RESPONSIVO = 1;
    Y += 126;
    if (c_est == 0) { const char *r[] = {_("Iniciar")}, *c[] = {T.ok}; int ct[] = {0}, id[] = {60}; botoes(1, r, c, ct, id); }
    else if (c_est == 1) { const char *r[] = {_("Volta"), _("Pausar")}, *c[] = {T.destaque, "#e0a32e"}; int ct[] = {1, 0}, id[] = {61, 60}; botoes(2, r, c, ct, id); }
    else { const char *r[] = {_("Zerar"), _("Continuar")}, *c[] = {T.perigo, T.ok}; int ct[] = {1, 0}, id[] = {62, 60}; botoes(2, r, c, ct, id); }
    if (nvoltas) {
        double vl = 40 * fk();
        grupo(_("VOLTAS"), nvoltas, vl);
        for (int k = nvoltas - 1; k >= 0; k--) {
            double ry = linha(NULL, NULL, vl) + (vl - 40) / 2; char a[32], b[32], n_[24];
            fmt_ms(c_volta[k] - (k ? c_volta[k - 1] : 0), a, sizeof a); fmt_ms(c_volta[k], b, sizeof b); snprintf(n_, sizeof n_, _("Volta %d"), k + 1);
            est_cor(cr, T.texto2, 1); est_texto(cr, n_, X0() + 18, ry + 25, 13, 0, 0, 0);
            est_cor(cr, T.texto, 1); est_texto(cr, a, X0() + CW() / 2, ry + 25, 14, 1, 1, 0);
            est_cor(cr, T.texto2, 1); est_texto(cr, b, XD(), ry + 25, 13, 0, 2, 0);
        }
    }
}

/* ---------- Temporizador ---------- */
static int t_est; static long t_fim, t_rest, t_total;   /* t_est: 0 nada, 1 correndo, 2 pausado */
static void timer_le(void) {
    FILE *f = fopen(TIMER, "r"); char l[96]; t_est = 0;
    if (f) { if (fgets(l, sizeof l, f)) {
        if (l[0] == 'P') { if (sscanf(l + 1, "%ld %ld", &t_rest, &t_total) == 2) t_est = 2; }
        else if (sscanf(l, "%ld %ld", &t_fim, &t_total) == 2) t_est = 1; } fclose(f); }
    if (t_est == 1 && t_fim <= time(NULL)) t_est = 0;   /* já tocou */
}
static void timer_grava(void) {
    if (!t_est) unlink(TIMER);
    else { FILE *f = fopen(TIMER ".novo", "w"); if (f) { if (t_est == 1) fprintf(f, "%ld\t%ld\n", t_fim, t_total); else fprintf(f, "P\t%ld\t%ld\n", t_rest, t_total); fclose(f); rename(TIMER ".novo", TIMER); } }
    avisa_despertador();
}
static void fmt_seg(long s, char *o, size_t n) { if (s >= 3600) snprintf(o, n, "%ld:%02ld:%02ld", s / 3600, (s % 3600) / 60, s % 60); else snprintf(o, n, "%02ld:%02ld", s / 60, s % 60); }
static void aba_timer(void) {
    cabecalho(NULL, 0);
    int dur = conf_le_int("relogio_timer", 300); char t[32];
    if (!t_est) {
        /* F6: com pouco espaço entre os − + (retrato ou fonte grande), o número sobe e os − + descem para uma fileira */
        fmt_seg(dur, t, sizeof t); double cx = X0() + CW() / 2, cy = Y + 56;
        int emp = est_mede(cr, t, 54, 1) > CW() - 2 * 112 - 10;
        est_cartao(cr, X0(), Y, CW(), emp ? 112 + 56 * fk() : 112, 0);
        double ny = emp ? Y + 62 * fk() + 8 : cy + 20, py = emp ? ny + 30 * fk() + 14 : cy + 6, ly = emp ? py - 26 : Y + 22;
        est_cor(cr, T.texto, 1); est_texto(cr, t, cx, ny, 54, 1, 1, 0);
        est_cor(cr, T.texto2, 1); est_texto(cr, _("min"), X0() + 64, ly, 11, 1, 1, 0); est_texto(cr, strcmp(idioma_atual(), "en") ? "seg" : "sec", XD() - 50, ly, 11, 1, 1, 0);
        passo(X0() + 40, py, 0, 70); passo(X0() + 88, py, 1, 71); passo(XD() - 74, py, 0, 72); passo(XD() - 26, py, 1, 73);
        Y += emp ? 124 + 56 * fk() : 124;
        static const int pre[] = {1, 3, 5, 10, 15, 30}; int npl = CW() < 460 ? 3 : 6; double gap = 8, bw = (CW() - gap * (npl - 1)) / npl;
        for (int i = 0; i < 6; i++) { char r[12]; snprintf(r, sizeof r, _("%d min"), pre[i]); double x = X0() + (i % npl) * (bw + gap), yy = Y + (i / npl) * 46;
            est_pilula(cr, x, yy, bw, 36, r, "#8b5cf6", dur != pre[i] * 60, 12.5); zona(x, yy - 6, bw, 48, 74 + i); }
        Y += 50 + (npl == 3 ? 46 : 0);
        const char *r[] = {_("Iniciar")}, *c[] = {T.ok}; int ct[] = {0}, id[] = {80}; botoes(1, r, c, ct, id);
        return;
    }
    long rest = t_est == 1 ? t_fim - time(NULL) : t_rest; if (rest < 0) rest = 0;
    double cx = X0() + CW() / 2, cy = Y + 92, R = 84, fr = t_total > 0 ? (double)rest / t_total : 0;
    est_cor(cr, T.texto2, 0.15); cairo_set_line_width(cr, 12); cairo_new_path(cr); cairo_arc(cr, cx, cy, R, 0, 2 * M_PI); cairo_stroke(cr);
    est_cor(cr, t_est == 2 ? "#e0a32e" : "#8b5cf6", 1); cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND); cairo_new_path(cr);
    if (fr > 0.002) { cairo_arc(cr, cx, cy, R, -M_PI / 2, -M_PI / 2 + 2 * M_PI * fr); cairo_stroke(cr); }
    fmt_seg(rest, t, sizeof t); est_cor(cr, T.texto, 1); est_texto(cr, t, cx, cy + 14, 38, 1, 1, 2 * R - 30);
    est_cor(cr, T.texto2, 1); est_texto(cr, t_est == 2 ? _("pausado") : _("restante"), cx, cy + 38, 11.5, 0, 1, 0);
    Y = cy + R + 22;
    if (t_est == 1) { const char *r[] = {_("Cancelar"), _("+1 min"), _("Pausar")}, *c[] = {T.perigo, "#8b5cf6", "#e0a32e"}; int ct[] = {1, 1, 0}, id[] = {81, 82, 83}; botoes(3, r, c, ct, id); }
    else { const char *r[] = {_("Cancelar"), _("Continuar")}, *c[] = {T.perigo, T.ok}; int ct[] = {1, 0}, id[] = {81, 84}; botoes(2, r, c, ct, id); }
}

/* ---------- Ajustes ---------- */
static const int SONECAS[] = {5, 10, 15, 20, 30}, LEMB[] = {0, 5, 10, 15, 30, 60};
static int idx_de(const int *v, int n, int x) { for (int i = 0; i < n; i++) if (v[i] == x) return i; return 1; }
static void aba_ajustes(void) {
    cabecalho(NULL, 0); char v[32];
    grupo(_("ALARME"), 3, LH);
    snprintf(v, sizeof v, "%d min", conf_le_int("relogio_soneca", 10)); controle(linha(_("Soneca"), _("quanto tempo até tocar de novo"), LH), v, 90, 91, 176);
    snprintf(v, sizeof v, "%d%%", conf_le_int("relogio_volume_toque", 100)); controle(linha(_("Volume mínimo"), _("o alarme sobe o volume até aqui"), LH), v, 92, 93, 176);
    { double ry = linha(_("Testar o som"), _("toca o alarme uma vez"), LH); double bx = XD() - 140; est_pilula(cr, bx, ry + 10, 140, 38, _("Tocar"), T.destaque, 0, 13.5); zona(bx - 4, ry + 4, 148, 50, 96); }
    grupo(_("CALENDÁRIO"), 1, LH);
    int l = conf_le_int("relogio_lembrete", 10); if (l) snprintf(v, sizeof v, _("%d min antes"), l); else snprintf(v, sizeof v, "%s", _("desligado"));
    controle(linha(_("Lembrete dos compromissos"), tem_cal() ? _("compromissos com hora") : _("instale o Calendário na Loja"), LH), v, 94, 95, 200);
}

/* ---------- tela ---------- */
static void desenha(void) {
    if (idioma_confere() && d) est_janela_app(d, win, _("Relógio"), "relogio");   /* idioma trocado ao vivo */
    cairo_push_group(cr); zonas_limpa(); tema_carrega();
    est_fundo(cr, W, H);
    Y = 8 - rol; FIM = 0;
    switch (aba) { case 0: aba_alarmes(); break; case 1: aba_cronometro(); break; case 2: aba_timer(); break; default: aba_ajustes(); }
    if (Y > FIM) FIM = Y;
    rol_max = (int)(FIM + rol - H + 6); if (rol_max < 0) rol_max = 0;
    if (rol > rol_max) { rol = rol_max; cairo_pattern_destroy(cairo_pop_group(cr)); desenha(); return; }
    if (rol_max > 0) { double area = H - 16, alt = area * (H / (double)(H + rol_max)); if (alt < 30) alt = 30;
        est_cor(cr, T.texto2, 0.35); est_ret(cr, W - 7, 8 + (area - alt) * rol / (double)rol_max, 4, alt, 2); cairo_fill(cr); }
    if (aviso[0] && !form) {
        cairo_select_font_face(cr, "DejaVu Sans", 0, 0); cairo_set_font_size(cr, 12.5 * EST_FONTE);
        cairo_text_extents_t te; cairo_text_extents(cr, aviso, &te); double aw = te.x_advance + 36, ax = X0() + (CW() - aw) / 2, ay = H - 52;
        est_cor(cr, "#0b1219", 0.88); est_ret(cr, ax, ay, aw, 38, 19); cairo_fill(cr);
        est_cor(cr, "#ffffff", 1); est_texto(cr, aviso, ax + aw / 2, ay + 24, 12.5, 0, 1, 0);
    }
    est_lateral(cr, 0, 0, ESQ, H, 0);   /* C98: lista branca afundada na Clássica */
    est_cor(cr, "#000000", T.escuro ? 0.3 : 0.06); cairo_rectangle(cr, ESQ, 0, 3, H); cairo_fill(cr);
    for (int i = 0; i < NABAS; i++) {
        double cy = 8 + i * CAT_H; int cont = i == 0 ? nal : -1;
        est_item_lateral(cr, 8, cy, ESQ - 16, CAT_H - 6, i == aba, ABA_ICO[i], ABA_COR[i], W < 600 ? "" : _(ABAS[i]), cont, 0);
        zona(0, cy, ESQ, CAT_H - 4, 1000 + i);
    }
    /* relógio pequeno no pé da coluna */
    { time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm); char s[16]; strftime(s, sizeof s, "%H:%M", &tm);
      EST_TEXTO_RESPONSIVO = 0; est_cor(cr, T.texto, 0.85); est_texto(cr, s, ESQ / 2.0, H - 22, W < 600 ? 15 : 26, 1, 1, ESQ - 10); EST_TEXTO_RESPONSIVO = 1; }
    if (form) desenha_form();
    cairo_pop_group_to_source(cr); cairo_paint(cr); cairo_surface_flush(sup); if (d) XFlush(d);
}
static void conf_passo(const char *k, const int *v, int n, int padrao, int delta) {
    int i = idx_de(v, n, conf_le_int(k, padrao)) + delta; if (i < 0) i = 0; if (i >= n) i = n - 1;
    char s[16]; snprintf(s, sizeof s, "%d", v[i]); conf_grava(k, s);
}
static int toque(int z) {
    if (form) {
        switch (z) {
        case 23: if (d) { est_foca(d, win); est_executa("teclado mostrar"); } break;
        case 30: f_h = (f_h + 23) % 24; break;
        case 31: f_h = (f_h + 1) % 24; break;
        case 32: f_m = (f_m + 55) % 60; break;
        case 33: f_m = (f_m + 5) % 60; break;
        case 34: f_m = (f_m + 59) % 60; break;
        case 35: f_m = (f_m + 1) % 60; break;
        case 40: case 41: case 42: case 43: case 44: case 45: case 46: f_dias ^= 1 << (z - 40); break;
        case 47: f_dias = 62; break;
        case 48: f_dias = 127; break;
        case 49: f_dias = 0; break;
        case 50: if (f_idx >= 0) { memmove(al + f_idx, al + f_idx + 1, sizeof(Alarme) * (nal - f_idx - 1)); nal--; salva_alarmes(); snprintf(aviso, sizeof aviso, _("Alarme excluído.")); }
                 form = 0; est_executa("teclado esconder"); break;
        case 51: form = 0; est_executa("teclado esconder"); break;
        case 52: {
            Alarme a = {0}; int maxid = 0; for (int i = 0; i < nal; i++) if (al[i].id > maxid) maxid = al[i].id;
            a.id = f_idx >= 0 ? al[f_idx].id : maxid + 1; a.h = f_h; a.m = f_m; a.dias = f_dias; a.ativo = 1;
            for (char *p = f_rot; *p; p++) if (*p == '\t' || *p == '\n') *p = ' ';
            snprintf(a.rot, sizeof a.rot, "%s", f_rot);
            if (f_idx >= 0) al[f_idx] = a; else if (nal < MAXAL) al[nal++] = a;
            qsort(al, nal, sizeof(Alarme), cmp_al); salva_alarmes();
            char em[40]; fmt_dur((long)(prox_alarme(&a, time(NULL)) - time(NULL)), em, sizeof em); snprintf(aviso, sizeof aviso, _("Alarme salvo: toca %s."), em);
            form = 0; est_executa("teclado esconder"); break; }
        }
        return 0;
    }
    if (z >= 1000) { aba = z - 1000; rol = 0; aviso[0] = 0; return 0; }
    aviso[0] = 0;
    switch (z) {
    case 10: if (nal >= MAXAL) snprintf(aviso, sizeof aviso, _("Limite de %d alarmes."), MAXAL); else abre_form(-1); break;
    case 11: est_executa("calendario"); break;
    case 60: if (c_est == 1) { c_acum += agora_ms() - c_ini; c_est = 2; } else { c_ini = agora_ms(); c_est = 1; } cron_grava(); break;
    case 61: if (c_est == 1 && nvoltas < 60) { c_volta[nvoltas++] = cron_total(); cron_grava(); } break;
    case 62: c_est = 0; c_acum = 0; nvoltas = 0; cron_grava(); break;
    case 70: case 71: case 72: case 73: {
        int dur = conf_le_int("relogio_timer", 300); dur += z == 70 ? -60 : z == 71 ? 60 : z == 72 ? -10 : 10;
        if (dur < 10) dur = 10;
        if (dur > 24 * 3600 - 1) dur = 24 * 3600 - 1;
        char s[16]; snprintf(s, sizeof s, "%d", dur); conf_grava("relogio_timer", s); break; }
    case 74: case 75: case 76: case 77: case 78: case 79: { static const int pre[] = {1, 3, 5, 10, 15, 30}; char s[16]; snprintf(s, sizeof s, "%d", pre[z - 74] * 60); conf_grava("relogio_timer", s); break; }
    case 80: t_total = conf_le_int("relogio_timer", 300); t_fim = time(NULL) + t_total; t_est = 1; timer_grava(); break;
    case 81: t_est = 0; timer_grava(); break;
    case 82: if (t_est == 1) { t_fim += 60; t_total += 60; timer_grava(); } break;
    case 83: if (t_est == 1) { t_rest = t_fim - time(NULL); if (t_rest < 1) t_rest = 1; t_est = 2; timer_grava(); } break;
    case 84: if (t_est == 2) { t_fim = time(NULL) + t_rest; t_est = 1; timer_grava(); } break;
    case 90: conf_passo("relogio_soneca", SONECAS, 5, 10, -1); break;
    case 91: conf_passo("relogio_soneca", SONECAS, 5, 10, 1); break;
    case 92: case 93: { int v = conf_le_int("relogio_volume_toque", 100) + (z == 92 ? -10 : 10); if (v < 30) v = 30; if (v > 100) v = 100;
                        char s[8]; snprintf(s, sizeof s, "%d", v); conf_grava("relogio_volume_toque", s); break; }
    case 94: conf_passo("relogio_lembrete", LEMB, 6, 10, -1); avisa_despertador(); break;
    case 95: conf_passo("relogio_lembrete", LEMB, 6, 10, 1); avisa_despertador(); break;
    case 96: est_executa("aplay -q " SOM_ALARME); break;
    default:
        if (z >= 100 && z < 100 + MAXAL && z - 100 < nal) { al[z - 100].ativo = !al[z - 100].ativo; salva_alarmes();
            if (al[z - 100].ativo) { char em[40]; fmt_dur((long)(prox_alarme(&al[z - 100], time(NULL)) - time(NULL)), em, sizeof em); snprintf(aviso, sizeof aviso, _("Toca %s."), em); } }
        else if (z >= 200 && z < 200 + MAXAL && z - 200 < nal) abre_form(z - 200);
    }
    return 0;
}

/* ---------- tela do alarme tocando ---------- */
static pid_t som_pid; static int vol_antes = -1;
static int volume_atual(void) {
    FILE *p = popen("amixer get 'Power Amplifier' 2>/dev/null", "r"); char l[160]; int v = -1;
    if (p) { while (fgets(l, sizeof l, p)) { char *q = strchr(l, '['); if (q && strchr(q, '%')) v = atoi(q + 1); } pclose(p); }
    return v;
}
static void acende_tela(int forte) {
    FILE *f = fopen("/tmp/standby-tela.pid", "r"); int p = 0; if (f) { if (fscanf(f, "%d", &p) != 1) p = 0; fclose(f); }
    if (forte && access("/tmp/standby-tela.acende", F_OK)) forte = 0;   /* imagem antiga: SIGUSR2 o mataria */
    if (p > 1) kill(p, forte ? SIGUSR2 : SIGUSR1);
}
/* volume lembrado (comando "volume", S96audio): o alarme NUNCA grava o arquivo; só o lê para saber se o usuário mudou o
   volume enquanto tocava (aí a escolha dele vale na restauração, não o valor de antes do alarme). 23/12, docs/13 SI1. */
static int vol_salvo(void) {
    const char *a = getenv("VOLUME_ARQ"); FILE *f = fopen(a && *a ? a : "/root/.estacao/volume", "r"); int v = -1;
    if (f) { if (fscanf(f, "%d", &v) != 1 || v < 0 || v > 100) v = -1; fclose(f); }
    return v;
}
static int vol_salvo_ini = -1;
/* registro do toque (23/12, SI4): cada aplay com o código de saída, para o teste e o diagnóstico de "não tocou" */
static const char *som_log(void) { const char *l = getenv("REL_LOG"); return l && *l ? l : "/tmp/relogio-toque.log"; }
/* volume passageiro (1.3, 23/12): pelo comando "volume temp N" (não grava o volume lembrado nem avisa a casca); imagem
   sem o "temp" (rc 2) → amixer direto, como antes */
static void vol_poe(int v) {
    char c[120]; snprintf(c, sizeof c, "volume temp %d >/dev/null 2>&1", v);
    if (est_sistema(c) != 0) { snprintf(c, sizeof c, "amixer set 'Power Amplifier' %d%% >/dev/null 2>&1", v); est_sistema(c); }
}
/* ---- som em laço contínuo (1.3, 23/12, retorno do Alan: "o loop não é decente") ----
   Antes: um aplay por repetição + 250 ms de espera = ~0,7–0,9 s de buraco a cada 1,2 s (o arquivo ainda tem 430 ms de
   silêncio no fim). Agora: UM aplay lendo PCM cru de um cano, e o filho escreve o som sem parar. A emenda é contínua
   (0 ms); o silêncio do começo + fim do arquivo é cortado para a maior pausa interna do próprio som (no bip-bip padrão,
   180 ms), para o ritmo ficar regular. Se o WAV não for PCM 8/16 bits, volta ao jeito antigo (um aplay por vez). */
typedef struct { unsigned char *pcm; size_t n, pausa; int can, taxa, bits; } SomPcm;
static int wav_le(const char *arq, SomPcm *o) {
    memset(o, 0, sizeof *o);
    FILE *f = fopen(arq, "rb"); if (!f) return 0;
    unsigned char h[12]; int ok = 0;
    if (fread(h, 1, 12, f) == 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4)) {
        unsigned char c[8];
        while (fread(c, 1, 8, f) == 8) {
            unsigned long tam = c[4] | c[5] << 8 | c[6] << 16 | (unsigned long)c[7] << 24;
            if (!memcmp(c, "fmt ", 4) && tam >= 16) {
                unsigned char fm[16]; if (fread(fm, 1, 16, f) != 16) break;
                if ((fm[0] | fm[1] << 8) != 1) break;   /* só PCM */
                o->can = fm[2] | fm[3] << 8; o->taxa = fm[4] | fm[5] << 8 | fm[6] << 16; o->bits = fm[14] | fm[15] << 8;
                if (fseek(f, (long)(tam - 16 + (tam & 1)), SEEK_CUR)) break;
            } else if (!memcmp(c, "data", 4) && o->can > 0 && (o->bits == 16 || o->bits == 8) && tam > 0 && tam < 8u << 20) {
                o->pcm = malloc(tam); if (!o->pcm) break;
                o->n = fread(o->pcm, 1, tam, f); ok = o->n > 0; break;
            } else if (fseek(f, (long)(tam + (tam & 1)), SEEK_CUR)) break;
        }
    }
    fclose(f);
    if (!ok) { free(o->pcm); o->pcm = NULL; return 0; }
    /* corta o silêncio do começo e do fim e mede a maior pausa interna (silêncio = |amostra| < ~1% do máximo) */
    int qb = o->bits / 8 * o->can; size_t nq = o->n / qb, pri = nq, ult = 0, corrida = 0, maior = 0, min_pausa = o->taxa / 50;
    for (size_t i = 0; i < nq; i++) {
        int a = o->bits == 16 ? (short)(o->pcm[i * qb] | o->pcm[i * qb + 1] << 8) : (o->pcm[i * qb] - 128) * 256;
        if (a < 0) a = -a;
        if (a >= 300) { if (pri == nq) pri = i; else if (corrida > maior) maior = corrida; ult = i; corrida = 0; }
        else corrida++;
    }
    if (pri == nq) { free(o->pcm); o->pcm = NULL; return 0; }   /* arquivo mudo */
    if (maior < min_pausa) maior = 0;
    size_t borda = pri + (nq - 1 - ult); if (maior > borda) maior = borda;   /* nunca mais pausa do que o arquivo tinha */
    memmove(o->pcm, o->pcm + pri * qb, (ult - pri + 1) * qb);
    o->n = (ult - pri + 1) * qb; o->pausa = maior * qb;
    unsigned char *m = realloc(o->pcm, o->n + o->pausa); if (!m) { free(o->pcm); o->pcm = NULL; return 0; }
    o->pcm = m; memset(o->pcm + o->n, o->bits == 8 ? 128 : 0, o->pausa); o->n += o->pausa;
    return 1;
}
static void som_registra(const char *fmt, long a, long b, long c) {
    FILE *l = fopen(som_log(), "a"); if (!l) return;
    fprintf(l, "%ld ", (long)time(NULL)); fprintf(l, fmt, a, b, c); fputc('\n', l); fclose(l);
}
/* filho do som: aplay único alimentado por cano; vezes <= 0 = até ser morto. Devolve ao terminar as "vezes". */
static void som_laco_continuo(SomPcm *s, int vezes, pid_t pai) {
    signal(SIGPIPE, SIG_IGN);
    int qb = s->bits / 8 * s->can;
    som_registra("laco periodo_ms=%ld pausa_ms=%ld taxa=%ld", (long)(s->n / qb * 1000 / s->taxa), (long)(s->pausa / qb * 1000 / s->taxa), s->taxa);
    for (int rep = 0, tent = 0; vezes <= 0 || rep < vezes; tent++) {
        if (getppid() != pai) _exit(0);
        int cano[2]; if (pipe(cano)) _exit(1);
        pid_t a = fork();
        if (a == 0) {
            dup2(cano[0], 0); close(cano[0]); close(cano[1]);
            int fd = open(som_log(), O_WRONLY | O_APPEND | O_CREAT, 0644); if (fd >= 0) { dup2(fd, 2); close(fd); }   /* underrun → registro */
            char c[8], r[16]; snprintf(c, sizeof c, "%d", s->can); snprintf(r, sizeof r, "%d", s->taxa);
            execlp("aplay", "aplay", "-q", "-t", "raw", "-f", s->bits == 16 ? "S16_LE" : "U8", "-c", c, "-r", r, "-", (char *)NULL); _exit(127);
        }
        close(cano[0]);
        if (a < 0) { close(cano[1]); _exit(1); }
        som_registra("aplay pid=%ld tentativa=%ld", (long)a, (long)tent + 1, 0);
        int quebrou = 0;
        while (!quebrou && (vezes <= 0 || rep < vezes)) {
            if (getppid() != pai) { kill(a, SIGTERM); _exit(0); }
            for (size_t f = 0; f < s->n; ) {
                ssize_t w = write(cano[1], s->pcm + f, s->n - f);
                if (w < 0) { if (errno == EINTR) continue; quebrou = 1; break; }
                f += w;
            }
            if (!quebrou) { rep++; som_registra("rep %ld", (long)rep, 0, 0); }
        }
        close(cano[1]);
        int st = 0; waitpid(a, &st, 0);
        int rc = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        som_registra("aplay fim rc=%ld reps=%ld", (long)rc, (long)rep, 0);
        if (!quebrou && rc == 0) break;   /* tocou as "vezes" */
        sleep(1);   /* som ocupado ou aplay morreu: tenta de novo em 1 s */
    }
}
static void som_inicia(int vezes) {
    int alvo = conf_le_int("relogio_volume_toque", 100), v = volume_atual();
    if (getenv("REL_VOLUME") && *getenv("REL_VOLUME")) alvo = atoi(getenv("REL_VOLUME"));   /* teste: volume baixo */
    vol_salvo_ini = vol_salvo();
    if (v >= 0 && v < alvo) { vol_antes = v; vol_poe(alvo); }   /* 1.3: 100% só enquanto toca (Alan, 23/12) */
    FILE *lg = fopen(som_log(), "a");
    if (lg) { fprintf(lg, "%ld inicio vezes=%d volume=%d alvo=%d\n", (long)time(NULL), vezes, v, alvo); fclose(lg); }
    pid_t pai = getpid();
    som_pid = fork();
    if (som_pid == 0) {
        setpgid(0, 0);
        signal(SIGTERM, SIG_DFL); signal(SIGINT, SIG_DFL); signal(SIGHUP, SIG_DFL);   /* o pai trata; o filho morre */
        const char *som = getenv("REL_SOM"); if (!som || !*som) som = SOM_ALARME;
        SomPcm s;
        if (wav_le(som, &s)) { som_laco_continuo(&s, vezes, pai); _exit(0); }
        for (int i = 0; vezes <= 0 || i < vezes; i++) {   /* reserva: WAV que não é PCM 8/16 bits */
            if (getppid() != pai) _exit(0);   /* o app morreu (kill -9): não fica tocando para sempre */
            pid_t a = fork();
            if (a == 0) {   /* stderr do aplay no registro: "não tocou" deixa rastro */
                int fd = open(som_log(), O_WRONLY | O_APPEND | O_CREAT, 0644); if (fd >= 0) { dup2(fd, 2); close(fd); }
                execlp("aplay", "aplay", "-q", som, (char *)NULL); _exit(127);
            }
            if (a < 0) _exit(1);
            int st = 0; waitpid(a, &st, 0);
            FILE *l = fopen(som_log(), "a");
            if (l) { fprintf(l, "%ld aplay %d rc=%d\n", (long)time(NULL), i + 1, WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st)); fclose(l); }
            usleep(WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 250000 : 1000000);
        }
        _exit(0);
    }
}
static void som_para(void) {
    if (som_pid > 0) { kill(-som_pid, SIGTERM); kill(som_pid, SIGTERM); waitpid(som_pid, NULL, 0); som_pid = 0;
        FILE *l = fopen(som_log(), "a"); if (l) { fprintf(l, "%ld fim\n", (long)time(NULL)); fclose(l); } }
    if (vol_antes >= 0) {
        int vs = vol_salvo(), v = (vs >= 0 && vs != vol_salvo_ini) ? vs : vol_antes;   /* o usuário mexeu: vale a escolha dele */
        vol_poe(v); vol_antes = -1;
    }
}
static volatile sig_atomic_t tq_sinal;
static void tq_ao_sinal(int s) { tq_sinal = s; }
static const char *tq_tipo, *tq_rot, *tq_hora; static unsigned tq_fase;
static void desenha_toque(void) {
    cairo_push_group(cr); zonas_limpa(); tema_carrega();
    int lem = !strcmp(tq_tipo, "lembrete"), tim = !strcmp(tq_tipo, "timer");
    const char *cor = lem ? "#d94f4f" : tim ? "#8b5cf6" : "#e07a2e";
    est_fundo(cr, W, H);
    /* sino que balança + ondas */
    double cx = W / 2.0, cy = 92;
    for (int i = 0; i < 3; i++) { double r = 46 + ((tq_fase * 6 + i * 22) % 66); est_cor(cr, cor, 0.35 * (1 - (r - 46) / 66.0)); cairo_set_line_width(cr, 3); cairo_new_path(cr); cairo_arc(cr, cx, cy, r, 0, 2 * M_PI); cairo_stroke(cr); }
    est_cor(cr, cor, 1); cairo_arc(cr, cx, cy, 44, 0, 2 * M_PI); cairo_fill(cr);
    cairo_save(cr); cairo_translate(cr, cx, cy); cairo_rotate(cr, sin(tq_fase * 1.3) * 0.25);
    est_glifo(cr, lem ? "calendario" : tim ? "ampulheta" : "sino", 0, 0, 46, "#ffffff", 1); cairo_restore(cr);
    time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm); char s[16]; strftime(s, sizeof s, "%H:%M", &tm);
    double k = fk(), yh = 214 + 18 * (k - 1), y2 = yh + 30 * k, y3 = y2 + 32 * k;   /* F6: as linhas descem com o texto */
    est_cor(cr, T.texto, 1); est_texto(cr, lem ? tq_hora : s, cx, yh, 56, 1, 1, 0);
    char l2[160]; snprintf(l2, sizeof l2, "%s", lem ? _("Lembrete do Calendário") : tim ? _("O tempo acabou") : _("Alarme"));
    est_cor(cr, cor, 1); est_texto(cr, l2, cx, y2, 14, 1, 1, W - 40);
    est_cor(cr, T.texto, 1); est_texto_caixa(cr, tq_rot, 30, y3 - 20 * EST_FONTE * 0.95, W - 60, 20, 1, 2, 1);
    double by = H - 104, bw = (W - 80) / 2.0;
    if (!lem && !tim) {
        char r[32]; snprintf(r, sizeof r, _("Soneca %d min"), conf_le_int("relogio_soneca", 10));
        est_pilula(cr, 30, by, bw, 76, r, T.destaque, 0, 20); zona(26, by - 8, bw + 8, 92, 1);
        est_pilula(cr, 50 + bw, by, bw, 76, _("Parar"), T.perigo, 0, 22); zona(46 + bw, by - 8, bw + 8, 92, 2);
    } else if (lem) {
        est_pilula(cr, 30, by, bw, 76, _("Abrir Calendário"), "#d94f4f", 1, 18); zona(26, by - 8, bw + 8, 92, 3);
        est_pilula(cr, 50 + bw, by, bw, 76, _("OK"), T.ok, 0, 22); zona(46 + bw, by - 8, bw + 8, 92, 2);
    } else { est_pilula(cr, W / 2.0 - bw / 2, by, bw, 76, _("OK"), T.ok, 0, 22); zona(W / 2.0 - bw / 2 - 4, by - 8, bw + 8, 92, 2); }
    cairo_pop_group_to_source(cr); cairo_paint(cr); cairo_surface_flush(sup); if (d) XFlush(d);
}
static int toque_main(const char *tipo, const char *rot, const char *hora) {
    tq_tipo = tipo; tq_rot = rot && rot[0] ? _(rot) : _("Alarme");   /* "Alarme"/"Temporizador" do despertador: traduzidos */ tq_hora = hora ? hora : "";
    if (getenv("REL_PNG")) { tema_carrega(); if (getenv("REL_W")) W = atoi(getenv("REL_W")); if (getenv("REL_H")) H = atoi(getenv("REL_H"));
        sup = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H); cr = cairo_create(sup); tq_fase = 3;
        desenha_toque(); cairo_surface_write_to_png(sup, getenv("REL_PNG")); return 0; }
    if (!(d = XOpenDisplay(NULL))) return 1;
    tema_carrega(); signal(SIGCHLD, SIG_DFL);
    scr = DefaultScreen(d); W = DisplayWidth(d, scr); H = DisplayHeight(d, scr);
    win = XCreateSimpleWindow(d, RootWindow(d, scr), 0, 0, W, H, 0, 0, BlackPixel(d, scr));
    est_janela_app(d, win, !strcmp(tipo, "lembrete") ? _("Lembrete") : _("Alarme"), "relogio-toque");
    XSelectInput(d, win, ExposureMask | ButtonPressMask | ButtonReleaseMask | StructureNotifyMask | KeyPressMask);
    XMapRaised(d, win);
    sup = cairo_xlib_surface_create(d, win, DefaultVisual(d, scr), W, H); cr = cairo_create(sup);
    acende_tela(1);
    int lem = !strcmp(tipo, "lembrete"); time_t ini = time(NULL), ult_acende = ini;
    {   /* desligar/reiniciar (SIGTERM) ou fechar no meio: para o som e devolve o volume (antes o volume do alarme ficava) */
        struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = tq_ao_sinal;   /* sem SA_RESTART: acorda o select */
        sigaction(SIGTERM, &sa, NULL); sigaction(SIGINT, &sa, NULL); sigaction(SIGHUP, &sa, NULL); }
    som_inicia(lem ? 2 : 0);
    /* para sozinho (s): o alarme toca em laço até Parar/Soneca, no máximo 10 min (Alan, 23/12; antes 5 min);
       REL_LIMITE=<s> só para teste */
    int limite = lem ? 120 : !strcmp(tipo, "timer") ? 60 : 600;
    if (getenv("REL_LIMITE") && atoi(getenv("REL_LIMITE")) > 0) limite = atoi(getenv("REL_LIMITE"));
    int alvo = -1, sair = 0, anima = 1; XEvent e;
    while (!sair) {
        while (!XPending(d) && !tq_sinal) {
            fd_set fs; FD_ZERO(&fs); FD_SET(ConnectionNumber(d), &fs); struct timeval tv = {anima ? 0 : 60, anima ? 150000 : 0};
            select(ConnectionNumber(d) + 1, &fs, NULL, NULL, &tv);
            if (anima) tq_fase++;
            desenha_toque();
            time_t t = time(NULL);
            if (anima && t - ult_acende >= 15) { acende_tela(0); ult_acende = t; XRaiseWindow(d, win); }   /* tela não apaga enquanto toca */
            if (anima && t - ini >= limite) {   /* não atendido: para o som e a animação (a tela pode apagar) */
                som_para(); anima = 0;
                if (!lem) { char r[200]; snprintf(r, sizeof r, _("%s (não atendido)"), tq_rot); tq_rot = strdup(r); }
            }
        }
        if (tq_sinal) break;
        XNextEvent(d, &e);
        if (est_pediu_fechar(&e)) break;
        if (e.type == Expose && e.xexpose.count == 0) desenha_toque();
        else if (e.type == ConfigureNotify) { W = e.xconfigure.width; H = e.xconfigure.height; cairo_xlib_surface_set_size(sup, W, H); }
        else if (e.type == KeyPress) { KeySym k = XLookupKeysym(&e.xkey, 0); if (k == XK_Escape || k == XK_Return) break; }
        else if (e.type == ButtonPress && e.xbutton.button == 1) alvo = zona_em(e.xbutton.x, e.xbutton.y);
        else if (e.type == ButtonRelease && e.xbutton.button == 1) {
            int z = zona_em(e.xbutton.x, e.xbutton.y); if (z < 0 || z != alvo) continue;
            if (z == 1) {   /* soneca */
                FILE *f = fopen(SONECA, "w"); if (f) { fprintf(f, "%ld\t%s\n", (long)(time(NULL) + conf_le_int("relogio_soneca", 10) * 60L), tq_rot); fclose(f); }
                avisa_despertador(); sair = 1;
            } else if (z == 2) sair = 1;
            else if (z == 3) { est_executa("calendario"); sair = 1; }
        }
    }
    som_para();
    return 0;
}

int main(int argc, char **argv) {
    EST_TEXTO_RESPONSIVO = 1;   /* F6 (24/12): rótulos com limite abreviam/"…" em vez de encolher (docs/36 §18) */
    tema_carrega(); idioma_inicia("relogio");   /* (só lê o estacao.conf; antes de qualquer texto) */
    if (argc >= 3 && !strcmp(argv[1], "--toque")) return toque_main(argv[2], argc > 3 ? argv[3] : "", argc > 4 ? argv[4] : "");
    carrega_alarmes(); cron_le(); timer_le();
    if (getenv("REL_PNG")) {   /* pré-visualização sem X */
        if (getenv("REL_TOQUE")) return toque_main(getenv("REL_TOQUE"), getenv("REL_ROT") ? getenv("REL_ROT") : "Trabalho", "14:30");
        if (getenv("REL_W")) W = atoi(getenv("REL_W"));   /* F6: prévia em retrato */
        if (getenv("REL_H")) H = atoi(getenv("REL_H"));
        tema_carrega(); aba = getenv("REL_ABA") ? atoi(getenv("REL_ABA")) : 0;
        if (getenv("REL_FORM")) abre_form(nal ? 0 : -1);
        sup = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H); cr = cairo_create(sup); desenha();
        cairo_surface_write_to_png(sup, getenv("REL_PNG")); return 0;
    }
    if (!(d = XOpenDisplay(NULL))) { fprintf(stderr, "sem DISPLAY\n"); return 1; }
    tema_carrega();   /* antes de qualquer desenho (lição de 08/12) */
    if (est_ja_aberto(d, "relogio")) return 0;
    signal(SIGCHLD, SIG_IGN);
    est_executa("despertador");   /* garante o serviço (sai na hora se já estiver rodando) */
    if (argc >= 2) for (int i = 0; i < NABAS; i++) if (!strncasecmp(argv[1], ABAS[i], 4)) aba = i;
    scr = DefaultScreen(d); W = DisplayWidth(d, scr); H = DisplayHeight(d, scr);
    win = XCreateSimpleWindow(d, RootWindow(d, scr), 0, 0, W, H, 0, 0, BlackPixel(d, scr));
    est_janela_app(d, win, _("Relógio"), "relogio");
    XSelectInput(d, win, ExposureMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask | StructureNotifyMask | KeyPressMask);
    XMapRaised(d, win);
    sup = cairo_xlib_surface_create(d, win, DefaultVisual(d, scr), W, H); cr = cairo_create(sup);
    int alvo = -1, px = 0, py = 0, rol0 = 0, apertado = 0, arrastou = 0; XEvent e; time_t ult = 0;
    for (;;) {
        while (!XPending(d)) {
            fd_set fs; FD_ZERO(&fs); FD_SET(ConnectionNumber(d), &fs);
            int rapido = (aba == 1 && c_est == 1) ? 100000 : (aba == 2 && t_est == 1) ? 250000 : 0;
            struct timeval tv = {rapido ? 0 : 20, rapido};
            int r = select(ConnectionNumber(d) + 1, &fs, NULL, NULL, &tv);
            if (r == 0 && !apertado) {
                if (aba == 2) timer_le();
                if (rapido || time(NULL) - ult >= 20) { if (!rapido) { carrega_alarmes(); ult = time(NULL); } desenha(); }
            }
        }
        XNextEvent(d, &e);
        if (est_pediu_fechar(&e)) break;
        if (e.type == Expose && e.xexpose.count == 0) { carrega_alarmes(); timer_le(); desenha(); }
        else if (e.type == ConfigureNotify && (e.xconfigure.width != W || e.xconfigure.height != H)) {
            W = e.xconfigure.width; H = e.xconfigure.height; cairo_xlib_surface_set_size(sup, W, H); desenha();
        } else if (e.type == KeyPress && form) {
            char b[16] = ""; KeySym k; int n = est_lookup(&e.xkey, b, sizeof b - 1, &k); b[n > 0 ? n : 0] = 0;
            if (est_tecla_colar(&e.xkey)) est_cola(d, win, f_rot, sizeof f_rot);
            else if (k == XK_Return || k == XK_KP_Enter) est_executa("teclado esconder");
            else if (k == XK_Escape) { form = 0; est_executa("teclado esconder"); }
            else if (k == XK_BackSpace) { size_t l = strlen(f_rot); while (l && (f_rot[l - 1] & 0xC0) == 0x80) l--; if (l) f_rot[l - 1] = 0; }
            else if (n > 0 && (unsigned char)b[0] >= 32 && strlen(f_rot) + n < sizeof f_rot - 1) strcat(f_rot, b);
            desenha();
        } else if (e.type == KeyPress && XLookupKeysym(&e.xkey, 0) == XK_Escape) break;
        else if (e.type == ButtonPress && e.xbutton.button == 1) {
            alvo = zona_em(e.xbutton.x, e.xbutton.y); px = e.xbutton.x; py = e.xbutton.y; rol0 = rol; apertado = 1; arrastou = 0;
            est_realca(cr, sup, px, py); XFlush(d);
        } else if (e.type == MotionNotify && apertado) {
            while (XCheckTypedWindowEvent(d, win, MotionNotify, &e)) ;
            int dy = e.xmotion.y - py;
            if (!form && px > ESQ && rol_max > 0 && (arrastou || abs(dy) > 12)) { arrastou = 1; rol = rol0 - dy; if (rol < 0) rol = 0; if (rol > rol_max) rol = rol_max; desenha(); }
        } else if (e.type == ButtonRelease && e.xbutton.button == 1 && apertado) {
            apertado = 0;
            if (arrastou) { arrastou = 0; desenha(); continue; }
            int z = zona_em(e.xbutton.x, e.xbutton.y);
            if (z >= 0 && z == alvo) { if (toque(z)) break; }
            desenha();
        }
    }
    return 0;
}
