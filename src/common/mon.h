/* Núcleo compartilhado pelos monitores de bandeja (gpu-monitor e cpu-monitor).
 * Cuida do ícone de cilindro, da bandeja, do tooltip, do popup de detalhes,
 * do menu de opções e das preferências. Cada monitor só fornece as leituras. */
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stddef.h>

#define MON_MAX_BARS 64

/* Marcas opcionais em MonState.lines (o popup as desenha; o --dump as traduz):
 *   MON_SECTION L"Título\tDetalhe\n"
 *       abre uma seção: título em semibold e detalhe opcional em cinza, à direita.
 *   L"Rótulo\t" MON_METER L"42" MON_METER L"Texto\n"
 *       barra horizontal de 0 a 100 antes do texto do valor. */
#define MON_SECTION L"\x01"
#define MON_METER   L"\x02"

/* Valor de um sensor.
 * Nunca funcionou        -> "N/A"  (a placa/OS não expõe)
 * Falhou 3x seguidas     -> "—"
 * Falhou 1-2x            -> mantém o último valor */
typedef struct {
    int    seen_ok;
    int    fails;
    double v;
} Field;

void           field_set(Field *f, int ok, double v);
int            field_ok(const Field *f);
const wchar_t *field_missing(const Field *f);

typedef struct {
    double  usage;              /* 0..100; < 0 = desconhecido */
    wchar_t title[128];         /* 1ª linha do popup (nome do dispositivo) */
    wchar_t tip[128];           /* tooltip da bandeja */
    wchar_t lines[4096];        /* "Rótulo\tValor\n" ... */
    int     nbars;              /* barras (ex.: uso por núcleo) */
    double  bars[MON_MAX_BARS];
    wchar_t barNames[MON_MAX_BARS][8];  /* opcional: rótulo de cada barra (vazio = índice) */
    wchar_t barsLabel[32];
} MonState;

typedef enum {
    MON_ICON_CPU = 0,
    MON_ICON_GPU,
    MON_ICON_RAM,
    MON_ICON_DISK,
    MON_ICON_NET
} MonIcon;

typedef struct {
    const wchar_t *appId;       /* "gpu-monitor" */
    const wchar_t *label;       /* "GPU" */
    COLORREF       accent;
    MonIcon        icon;        /* símbolo exibido na faixa da barra */
    const wchar_t *notFound;    /* texto quando init() falha */
    int  (*init)(void);         /* 1 = pronto; 0 = tenta de novo em 10 s */
    void (*sample)(double dt, MonState *st);  /* dt em segundos (relógio monotônico) */
    void (*shutdown)(void);
    void (*dump)(void (*out)(const wchar_t *)); /* opcional: dados brutos (--dump) */
} MonDesc;

int  mon_run(const MonDesc *d, HINSTANCE hi, LPWSTR cmdline);

void appendf(wchar_t *buf, size_t cap, const wchar_t *fmt, ...);
/* Números como no Windows em pt-BR: vírgula decimal e espaço antes da
 * unidade ("442,1 GiB", "0,3 ms"). fmt_bytes e fmt_field já saem assim;
 * fmt_comma troca o ponto pela vírgula num texto montado à mão. */
void fmt_comma(wchar_t *s);
void fmt_bytes(wchar_t *out, size_t cap, double bytes);
void fmt_field(wchar_t *out, size_t cap, const Field *f, const wchar_t *fmt);
