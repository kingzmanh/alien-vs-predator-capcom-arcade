#ifndef IMPORT_H
#define IMPORT_H
/* builds outdir (the 'roms' folder) from avsp.zip and qsound_hle.zip; 0 = done, else err holds why not */
int rom_import(const char *avsp_zip, const char *qs_zip, const char *outdir, char *err, int errn);
#endif
