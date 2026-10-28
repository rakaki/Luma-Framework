#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

// shoot.exe <windowTitle> <out.bmp> [scale] [cropX cropY cropW cropH]
int main(int argc, char** argv)
{
    if (argc < 3) { printf("usage: shoot.exe <title> <out.bmp> [scale] [x y w h]\n"); return 1; }

    WCHAR title[512];
    MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, title, 512);
    HWND hwnd = FindWindowW(NULL, title);
    if (!hwnd) { printf("window not found\n"); return 2; }
    if (IsIconic(hwnd)) { printf("window minimized\n"); return 7; }

    // BitBlt reads from the screen, so anything covering the game would be captured
    // instead. Bring it back to the foreground first.
    SetForegroundWindow(hwnd);
    Sleep(250);

    RECT rc;
    GetClientRect(hwnd, &rc);
    POINT pt = {0, 0};
    ClientToScreen(hwnd, &pt);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) { printf("bad size\n"); return 4; }

    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, w, h, screen, pt.x, pt.y, SRCCOPY);
    SelectObject(mem, old);

    BITMAPINFOHEADER bi = {0};
    bi.biSize = sizeof(BITMAPINFOHEADER);
    bi.biWidth = w;
    bi.biHeight = -h;
    bi.biPlanes = 1;
    bi.biBitCount = 24;
    bi.biCompression = BI_RGB;

    int row = ((w * 3 + 3) / 4) * 4;
    unsigned char* pixels = (unsigned char*)malloc(row * h);
    GetDIBits(mem, bmp, 0, h, pixels, (BITMAPINFO*)&bi, DIB_RGB_COLORS);

    int scale = 1, cx = 0, cy = 0, cw = w, ch = h;
    if (argc > 3) scale = atoi(argv[3]);
    if (argc > 7) { cx = atoi(argv[4]); cy = atoi(argv[5]); cw = atoi(argv[6]); ch = atoi(argv[7]); }
    if (scale < 1) scale = 1;
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx + cw > w) cw = w - cx;
    if (cy + ch > h) ch = h - cy;

    int ow = cw / scale, oh = ch / scale;
    if (ow < 1) ow = 1;
    if (oh < 1) oh = 1;
    int orow = ((ow * 3 + 3) / 4) * 4;
    unsigned char* out = (unsigned char*)malloc(orow * oh);
    memset(out, 0, orow * oh);
    for (int y = 0; y < oh; ++y)
    {
        for (int x = 0; x < ow; ++x)
        {
            const unsigned char* s = pixels + (size_t)(cy + y * scale) * row + (size_t)(cx + x * scale) * 3;
            unsigned char* d = out + (size_t)y * orow + (size_t)x * 3;
            d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
        }
    }

    BITMAPFILEHEADER fh = {0};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + orow * oh;

    BITMAPINFOHEADER obi = bi;
    obi.biWidth = ow;
    obi.biHeight = -oh;
    obi.biSizeImage = orow * oh;

    FILE* f = NULL;
    if (fopen_s(&f, argv[2], "wb") != 0 || !f) { printf("open failed\n"); return 6; }
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&obi, sizeof(obi), 1, f);
    fwrite(out, 1, orow * oh, f);
    fclose(f);

    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    free(pixels);
    free(out);
    printf("saved %dx%d (crop %d,%d %dx%d scale %d)\n", ow, oh, cx, cy, cw, ch, scale);
    return 0;
}
