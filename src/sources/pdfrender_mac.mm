// PDF page rendering with the macOS built-in PDF engine (CoreGraphics).
// Compiled without ARC and without Qt headers.

#include "../headers/pdfrender.hpp"

#include <math.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

extern "C" {

void *spPdfOpen(const char *path)
{
    if (path == NULL)
        return NULL;
    CFStringRef cfPath = CFStringCreateWithCString(NULL, path, kCFStringEncodingUTF8);
    if (cfPath == NULL)
        return NULL;
    CFURLRef url = CFURLCreateWithFileSystemPath(NULL, cfPath, kCFURLPOSIXPathStyle, false);
    CFRelease(cfPath);
    if (url == NULL)
        return NULL;
    CGPDFDocumentRef doc = CGPDFDocumentCreateWithURL(url);
    CFRelease(url);
    if (doc == NULL)
        return NULL;
    // Documents protected by a password cannot be rendered.
    if (CGPDFDocumentIsEncrypted(doc) && !CGPDFDocumentIsUnlocked(doc))
    {
        if (!CGPDFDocumentUnlockWithPassword(doc, ""))
        {
            CGPDFDocumentRelease(doc);
            return NULL;
        }
    }
    return (void *)doc;
}

int spPdfPageCount(void *doc)
{
    if (doc == NULL)
        return 0;
    return (int)CGPDFDocumentGetNumberOfPages((CGPDFDocumentRef)doc);
}

int spPdfPageSize(void *doc, int pageIndex, double *width, double *height)
{
    if (doc == NULL || width == NULL || height == NULL)
        return 0;
    CGPDFPageRef page = CGPDFDocumentGetPage((CGPDFDocumentRef)doc, (size_t)(pageIndex + 1));
    if (page == NULL)
        return 0;
    CGRect box = CGPDFPageGetBoxRect(page, kCGPDFCropBox);
    double w = box.size.width;
    double h = box.size.height;
    int angle = CGPDFPageGetRotationAngle(page);
    if (angle == 90 || angle == 270 || angle == -90 || angle == -270)
    {
        double t = w;
        w = h;
        h = t;
    }
    if (w <= 0 || h <= 0)
        return 0;
    *width = w;
    *height = h;
    return 1;
}

int spPdfRenderPage(void *doc, int pageIndex, int width, int height, unsigned char *rgba)
{
    if (doc == NULL || rgba == NULL || width <= 0 || height <= 0)
        return 0;
    CGPDFPageRef page = CGPDFDocumentGetPage((CGPDFDocumentRef)doc, (size_t)(pageIndex + 1));
    if (page == NULL)
        return 0;

    CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(rgba, (size_t)width, (size_t)height, 8, (size_t)width * 4,
                                             colorSpace, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(colorSpace);
    if (ctx == NULL)
        return 0;

    CGRect target = CGRectMake(0, 0, width, height);
    CGContextSetRGBFillColor(ctx, 1.0, 1.0, 1.0, 1.0);
    CGContextFillRect(ctx, target);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);

    // Fits the page into the picture, keeping the proportions and applying the page rotation.
    // CGPDFPageGetDrawingTransform only ever scales DOWN, so a page smaller than the picture
    // (an A4 page is 595x842 points) would stay small in a big white frame. The transform is
    // therefore taken for a rectangle of the page's own size (scale 1) and the scaling is added here.
    double pw = 0, ph = 0;
    if (!spPdfPageSize(doc, pageIndex, &pw, &ph))
    {
        CGContextRelease(ctx);
        return 0;
    }
    const double scale = fmin((double)width / pw, (double)height / ph);
    CGContextTranslateCTM(ctx, ((double)width - pw * scale) / 2.0, ((double)height - ph * scale) / 2.0);
    CGContextScaleCTM(ctx, scale, scale);
    CGAffineTransform transform = CGPDFPageGetDrawingTransform(page, kCGPDFCropBox, CGRectMake(0, 0, pw, ph), 0, true);
    CGContextConcatCTM(ctx, transform);
    CGContextDrawPDFPage(ctx, page);

    CGContextRelease(ctx);
    return 1;
}

void spPdfClose(void *doc)
{
    if (doc != NULL)
        CGPDFDocumentRelease((CGPDFDocumentRef)doc);
}

} // extern "C"
