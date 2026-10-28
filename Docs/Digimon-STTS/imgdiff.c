#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct { int w, h, row, data_off; unsigned char* px; } Img;

static int LoadBmp(const char* path, Img* img)
{
    FILE* f = NULL;
    if (fopen_s(&f, path, "rb") != 0 || !f) return 0;
    BITMAPFILEHEADER fh;
    BITMAPINFOHEADER bi;
    if (fread(&fh, sizeof(fh), 1, f) != 1) { fclose(f); return 0; }
    if (fread(&bi, sizeof(bi), 1, f) != 1) { fclose(f); return 0; }
    if (bi.biBitCount != 24) { fclose(f); return 0; }
    img->w = bi.biWidth;
    img->h = abs(bi.biHeight);
    img->row = ((img->w * 3 + 3) / 4) * 4;
    img->data_off = fh.bfOffBits;
    img->px = (unsigned char*)malloc(img->row * img->h);
    fseek(f, img->data_off, SEEK_SET);
    size_t got = fread(img->px, 1, (size_t)img->row * img->h, f);
    fclose(f);
    return got == (size_t)img->row * img->h;
}

int main(int argc, char** argv)
{
    if (argc < 4) { printf("usage: imgdiff.exe <a.bmp> <b.bmp> <out_diff.bmp>\n"); return 1; }
    Img a = {0}, b = {0};
    if (!LoadBmp(argv[1], &a)) { printf("load a failed\n"); return 2; }
    if (!LoadBmp(argv[2], &b)) { printf("load b failed\n"); return 3; }
    if (a.w != b.w || a.h != b.h) { printf("size mismatch %dx%d vs %dx%d\n", a.w, a.h, b.w, b.h); return 4; }

    unsigned char* out = (unsigned char*)malloc(a.row * a.h);
    memset(out, 0, (size_t)a.row * a.h);
    double sum = 0;
    int maxdiff = 0, changed = 0;
    for (int y = 0; y < a.h; ++y)
    {
        unsigned char* ra = a.px + (size_t)y * a.row;
        unsigned char* rb = b.px + (size_t)y * b.row;
        unsigned char* ro = out + (size_t)y * a.row;
        for (int x = 0; x < a.w; ++x)
        {
            int d = abs((int)ra[x*3] - (int)rb[x*3]) + abs((int)ra[x*3+1] - (int)rb[x*3+1]) + abs((int)ra[x*3+2] - (int)rb[x*3+2]);
            if (d > maxdiff) maxdiff = d;
            if (d > 8) ++changed;
            sum += d;
            unsigned char v = (unsigned char)(d > 255 ? 255 : d);
            ro[x*3] = ro[x*3+1] = ro[x*3+2] = v;
        }
    }

    BITMAPFILEHEADER fh = {0};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + (DWORD)((size_t)a.row * a.h);
    BITMAPINFOHEADER bi = {0};
    bi.biSize = sizeof(bi);
    bi.biWidth = a.w;
    bi.biHeight = -a.h;
    bi.biPlanes = 1;
    bi.biBitCount = 24;
    bi.biCompression = BI_RGB;
    bi.biSizeImage = (DWORD)((size_t)a.row * a.h);

    FILE* f = NULL;
    if (fopen_s(&f, argv[3], "wb") != 0 || !f) return 5;
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&bi, sizeof(bi), 1, f);
    fwrite(out, 1, (size_t)a.row * a.h, f);
    fclose(f);

    printf("size %dx%d mean_abs_diff=%.3f max=%d changed_px=%d (%.1f%%)\n",
        a.w, a.h, sum / (double)(a.w * a.h * 3), maxdiff, changed, 100.0 * changed / (double)(a.w * a.h));
    return 0;
}
