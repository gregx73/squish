/* Spotlight importer for .sqi: reads the 15-byte header (sqi_info) and reports pixel dimensions etc.,
 * which is what Finder shows under the file name ("Show item info") and in Get Info.
 * Classic CFPlugIn .mdimporter, embedded in the app at Contents/Library/Spotlight/. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFPlugInCOM.h>
#include <CoreServices/CoreServices.h>
#include <stdio.h>
#include "../sqi.h"

#define PLUGIN_ID "C46F7FF9-BB10-42C8-9609-8B58F2CE5AF0"

static Boolean GetMetadataForFile(void *self, CFMutableDictionaryRef attrs, CFStringRef uti, CFStringRef path) {
    (void)self; (void)uti;
    char p[4096];
    if (!CFStringGetFileSystemRepresentation(path, p, sizeof p)) return false;
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    uint8_t head[15];
    size_t n = fread(head, 1, sizeof head, f);
    fclose(f);
    int w, h, ch, ll, q;
    if (sqi_info(head, n, &w, &h, &ch, &ll, &q) != SQI_OK) return false;
    long long px = (long long)w * h;
    int bits = 8;
    CFNumberRef nw = CFNumberCreate(NULL, kCFNumberIntType, &w), nh = CFNumberCreate(NULL, kCFNumberIntType, &h);
    CFNumberRef np = CFNumberCreate(NULL, kCFNumberLongLongType, &px), nb = CFNumberCreate(NULL, kCFNumberIntType, &bits);
    CFDictionarySetValue(attrs, kMDItemPixelWidth, nw);
    CFDictionarySetValue(attrs, kMDItemPixelHeight, nh);
    CFDictionarySetValue(attrs, kMDItemPixelCount, np);
    CFDictionarySetValue(attrs, kMDItemBitsPerSample, nb);
    CFDictionarySetValue(attrs, kMDItemColorSpace, ch <= 2 ? CFSTR("Gray") : CFSTR("RGB"));
    CFDictionarySetValue(attrs, kMDItemHasAlphaChannel, (ch == 2 || ch == 4) ? kCFBooleanTrue : kCFBooleanFalse);
    int version = head[3] - '0';   /* digit in the magic: 3 = "SQI3" */
    CFStringRef desc = ll ? CFStringCreateWithFormat(NULL, NULL, CFSTR("Squish image (format v%d), lossless"), version)
                          : CFStringCreateWithFormat(NULL, NULL, CFSTR("Squish image (format v%d), lossy q%d"), version, q);
    CFStringRef ver = CFStringCreateWithFormat(NULL, NULL, CFSTR("%d"), version);
    CFDictionarySetValue(attrs, kMDItemDescription, desc);
    CFDictionarySetValue(attrs, kMDItemVersion, ver);
    CFRelease(desc); CFRelease(ver);
    CFRelease(nw); CFRelease(nh); CFRelease(np); CFRelease(nb);
    return true;
}

/* ---- standard CFPlugIn / COM boilerplate for MDImporter ---- */
typedef struct { MDImporterInterfaceStruct *vtbl; CFUUIDRef factoryID; UInt32 refCount; } Plugin;

static HRESULT QueryInterface(void *self, REFIID iid, LPVOID *ppv);
static ULONG AddRef(void *self) { return ++((Plugin *)self)->refCount; }
static ULONG Release(void *self) {
    Plugin *p = self;
    if (--p->refCount) return p->refCount;
    CFUUIDRef fid = p->factoryID;
    free(p->vtbl); free(p);
    if (fid) { CFPlugInRemoveInstanceForFactory(fid); CFRelease(fid); }
    return 0;
}
static MDImporterInterfaceStruct vtable = { NULL, QueryInterface, AddRef, Release, GetMetadataForFile };

static HRESULT QueryInterface(void *self, REFIID iid, LPVOID *ppv) {
    CFUUIDRef want = CFUUIDCreateFromUUIDBytes(kCFAllocatorDefault, iid);
    HRESULT r = E_NOINTERFACE;
    *ppv = NULL;
    if (CFEqual(want, kMDImporterInterfaceID) || CFEqual(want, IUnknownUUID)) { AddRef(self); *ppv = self; r = S_OK; }
    CFRelease(want);
    return r;
}

void *SquishImporterFactory(CFAllocatorRef allocator, CFUUIDRef typeID) {
    (void)allocator;
    if (!CFEqual(typeID, kMDImporterTypeID)) return NULL;
    Plugin *p = malloc(sizeof *p);
    MDImporterInterfaceStruct *v = malloc(sizeof *v);
    if (!p || !v) { free(p); free(v); return NULL; }
    *v = vtable;
    p->vtbl = v; p->refCount = 1;
    p->factoryID = CFUUIDCreateFromString(kCFAllocatorDefault, CFSTR(PLUGIN_ID));
    CFPlugInAddInstanceForFactory(p->factoryID);
    return p;
}
