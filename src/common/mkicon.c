/* Gera o .ico embutido em cada monitor (usado só durante o build.bat).
 * Uso: mkicon.exe <saida.ico> <RRGGBB>
 *
 * Contorno cinza médio (visível em fundos claros e escuros) com o cilindro
 * cheio em 65% na cor de destaque do monitor. Tamanhos: 16, 20, 24, 32 e 48 px
 * em DIB 32 bits (compatível com toda a API Win32) + 256 px em PNG (WIC). */
#define COBJMACROS
#include "cylinder.h"
#include <objbase.h>
#include <wincodec.h>
#include <stdio.h>
#include <stdlib.h>

#pragma pack(push, 1)
typedef struct {
    WORD reserved, type, count;
} IcoHeader;

typedef struct {
    BYTE  width, height, colorCount, reserved;
    WORD  planes, bitCount;
    DWORD bytesInRes, imageOffset;
} IcoEntry;
#pragma pack(pop)

typedef struct {
    int    size;
    BYTE  *data;
    DWORD  len;
} Frame;

/* Monta uma entrada DIB 32 bits (BITMAPINFOHEADER + pixels invertidos + máscara AND). */
static int make_dib(int s, const DWORD *px, Frame *f)
{
    int maskStride = ((s + 31) / 32) * 4;
    DWORD xorBytes = (DWORD)s * (DWORD)s * 4;
    DWORD andBytes = (DWORD)maskStride * (DWORD)s;
    DWORD total = sizeof(BITMAPINFOHEADER) + xorBytes + andBytes;
    BYTE *buf = calloc(1, total);
    if (!buf) return 0;

    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)buf;
    bh->biSize = sizeof *bh;
    bh->biWidth = s;
    bh->biHeight = s * 2;   /* altura dobrada: imagem XOR + máscara AND */
    bh->biPlanes = 1;
    bh->biBitCount = 32;
    bh->biCompression = BI_RGB;
    bh->biSizeImage = xorBytes + andBytes;

    DWORD *dst = (DWORD *)(buf + sizeof *bh);
    BYTE  *msk = buf + sizeof *bh + xorBytes;
    for (int y = 0; y < s; y++) {
        const DWORD *srcRow = px + (size_t)(s - 1 - y) * s;   /* DIB é de baixo para cima */
        memcpy(dst + (size_t)y * s, srcRow, (size_t)s * 4);
        BYTE *mRow = msk + (size_t)y * maskStride;
        for (int x = 0; x < s; x++) {
            if ((srcRow[x] >> 24) == 0) mRow[x >> 3] |= (BYTE)(0x80 >> (x & 7));
        }
    }

    f->size = s;
    f->data = buf;
    f->len  = total;
    return 1;
}

/* Codifica a imagem s*s BGRA como PNG via WIC (para o tamanho 256 px). */
static int make_png(int s, const DWORD *px, Frame *f)
{
    int ok = 0;
    IWICImagingFactory    *fac = NULL;
    IStream               *stm = NULL;
    IWICBitmapEncoder     *enc = NULL;
    IWICBitmapFrameEncode *frm = NULL;
    HGLOBAL hg = NULL;

    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWICImagingFactory, (void **)&fac))) goto done;
    if (FAILED(CreateStreamOnHGlobal(NULL, TRUE, &stm))) goto done;
    if (FAILED(IWICImagingFactory_CreateEncoder(fac, &GUID_ContainerFormatPng, NULL, &enc))) goto done;
    if (FAILED(IWICBitmapEncoder_Initialize(enc, stm, WICBitmapEncoderNoCache))) goto done;
    if (FAILED(IWICBitmapEncoder_CreateNewFrame(enc, &frm, NULL))) goto done;
    if (FAILED(IWICBitmapFrameEncode_Initialize(frm, NULL))) goto done;
    if (FAILED(IWICBitmapFrameEncode_SetSize(frm, (UINT)s, (UINT)s))) goto done;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(IWICBitmapFrameEncode_SetPixelFormat(frm, &fmt))) goto done;
    if (FAILED(IWICBitmapFrameEncode_WritePixels(frm, (UINT)s, (UINT)s * 4,
                                                 (UINT)s * (UINT)s * 4, (BYTE *)px))) goto done;
    if (FAILED(IWICBitmapFrameEncode_Commit(frm))) goto done;
    if (FAILED(IWICBitmapEncoder_Commit(enc))) goto done;

    STATSTG st;
    if (FAILED(IStream_Stat(stm, &st, STATFLAG_NONAME)) || st.cbSize.QuadPart == 0) goto done;
    if (FAILED(GetHGlobalFromStream(stm, &hg))) goto done;
    void *mem = GlobalLock(hg);
    if (!mem) goto done;

    DWORD len = (DWORD)st.cbSize.QuadPart;
    BYTE *buf = malloc(len);
    if (buf) {
        memcpy(buf, mem, len);
        f->size = s;
        f->data = buf;
        f->len  = len;
        ok = 1;
    }
    GlobalUnlock(hg);

done:
    if (frm) IWICBitmapFrameEncode_Release(frm);
    if (enc) IWICBitmapEncoder_Release(enc);
    if (stm) IStream_Release(stm);
    if (fac) IWICImagingFactory_Release(fac);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "uso: mkicon <saida.ico> <RRGGBB>\n");
        return 1;
    }
    char *end = NULL;
    unsigned long rgb = strtoul(argv[2], &end, 16);
    if (!end || *end || rgb > 0xFFFFFFul) {
        fprintf(stderr, "cor invalida: %s\n", argv[2]);
        return 1;
    }
    COLORREF acc = RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
    COLORREF fg  = RGB(120, 120, 120);   /* contraste equilibrado em temas claro e escuro */
    const double fill = 0.65;

    static const int SIZES[] = { 16, 20, 24, 32, 48, 256 };
    enum { N = (int)(sizeof SIZES / sizeof SIZES[0]) };
    Frame frames[N] = { 0 };

    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) return 1;

    int ok = 1;
    for (int i = 0; i < N && ok; i++) {
        int s = SIZES[i];
        DWORD *px = malloc((size_t)s * s * sizeof *px);
        if (!px) { ok = 0; break; }
        draw_cylinder(s, fill, fg, acc, px);
        ok = s >= 256 ? make_png(s, px, &frames[i]) : make_dib(s, px, &frames[i]);
        free(px);
    }

    if (ok) {
        FILE *fp = NULL;
        if (fopen_s(&fp, argv[1], "wb") != 0 || !fp) ok = 0;
        if (ok) {
            IcoHeader hdr = { 0, 1, N };
            ok = fwrite(&hdr, sizeof hdr, 1, fp) == 1;
            DWORD off = (DWORD)(sizeof hdr + N * sizeof(IcoEntry));
            for (int i = 0; i < N && ok; i++) {
                IcoEntry e = {
                    (BYTE)(frames[i].size >= 256 ? 0 : frames[i].size),
                    (BYTE)(frames[i].size >= 256 ? 0 : frames[i].size),
                    0, 0, 1, 32, frames[i].len, off
                };
                off += frames[i].len;
                ok = fwrite(&e, sizeof e, 1, fp) == 1;
            }
            for (int i = 0; i < N && ok; i++)
                ok = fwrite(frames[i].data, frames[i].len, 1, fp) == 1;
            if (fclose(fp) != 0) ok = 0;
        }
    }

    for (int i = 0; i < N; i++) free(frames[i].data);
    CoUninitialize();
    if (!ok) { fprintf(stderr, "falha ao gerar %s\n", argv[1]); return 1; }
    return 0;
}
