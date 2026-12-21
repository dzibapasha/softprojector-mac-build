// Checks the macOS PDF renderer used by the presentation import (no Qt needed).
// Usage: pdfrender_test file.pdf   (expects the 2-page file from make_test_pdf.py)
#include "../src/headers/pdfrender.hpp"

#include <cstdio>
#include <vector>

int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;

    void *doc = spPdfOpen(argv[1]);
    if (!doc)
    {
        std::puts("FAIL: cannot open the PDF");
        return 1;
    }

    const int pages = spPdfPageCount(doc);
    int failures = 0;
    for (int i = 0; i < pages; ++i)
    {
        double w = 0, h = 0;
        if (!spPdfPageSize(doc, i, &w, &h))
        {
            std::printf("FAIL: page %d size\n", i + 1);
            ++failures;
            continue;
        }
        const int W = 800;
        const int H = int(800.0 * h / w + 0.5);
        std::vector<unsigned char> buffer(size_t(W) * H * 4, 0);
        if (!spPdfRenderPage(doc, i, W, H, buffer.data()))
        {
            std::printf("FAIL: page %d render\n", i + 1);
            ++failures;
            continue;
        }
        long dark = 0, white = 0;
        for (size_t p = 0; p < buffer.size(); p += 4)
        {
            if (buffer[p] < 100 && buffer[p + 1] < 100 && buffer[p + 2] < 100)
                ++dark;
            if (buffer[p] > 240 && buffer[p + 1] > 240 && buffer[p + 2] > 240)
                ++white;
        }
        std::printf("page %d: %.0fx%.0f pt -> %dx%d px, dark=%ld white=%ld\n", i + 1, w, h, W, H, dark, white);
        // the page has black text on a white background, and it must not be upside down or empty
        if (dark < 300 || white < 10000)
            ++failures;
        // the text is drawn in the middle of the page: the top quarter must be white only
        long darkTop = 0;
        for (int y = 0; y < H / 4; ++y)
            for (int x = 0; x < W; ++x)
                if (buffer[(size_t(y) * W + x) * 4] < 100)
                    ++darkTop;
        // the page must fill the whole picture: the corner square must reach the bottom-left corner
        // (CoreGraphics never scales a page up by itself, which once left small pages in a big white frame)
        const unsigned char *corner = &buffer[(size_t(H - 3) * W + 3) * 4];
        if (corner[0] > 100)
        {
            std::printf("FAIL: page %d does not fill the picture (bottom-left corner is not dark)\n", i + 1);
            ++failures;
        }
        if (darkTop != 0)
        {
            std::printf("FAIL: page %d has dark pixels in the top quarter (image may be flipped)\n", i + 1);
            ++failures;
        }
    }
    spPdfClose(doc);

    if (pages != 2)
    {
        std::printf("FAIL: expected 2 pages, got %d\n", pages);
        ++failures;
    }
    std::puts(failures == 0 ? "PDF RENDER OK" : "PDF RENDER FAILED");
    return failures == 0 ? 0 : 1;
}
