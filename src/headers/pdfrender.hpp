// Tiny C interface to render PDF pages. Implemented with the built-in macOS PDF engine
// (pdfrender_mac.mm); on other systems the functions in picturewidget_import.cpp return "not supported".
// No Qt types here on purpose: the macOS file is compiled without Qt headers.
#ifndef PDFRENDER_HPP
#define PDFRENDER_HPP

#ifdef __cplusplus
extern "C" {
#endif

// Opens a PDF file. Returns NULL if it cannot be opened (missing, damaged, or protected by a password).
void *spPdfOpen(const char *path);
int spPdfPageCount(void *doc);
// Page size in points, rotation already applied. Returns 0 on failure.
int spPdfPageSize(void *doc, int pageIndex, double *width, double *height);
// Draws the page on a white background into a buffer of width*height*4 bytes (RGBA, premultiplied). Returns 0 on failure.
int spPdfRenderPage(void *doc, int pageIndex, int width, int height, unsigned char *rgba);
void spPdfClose(void *doc);

#ifdef __cplusplus
}
#endif

#endif // PDFRENDER_HPP
