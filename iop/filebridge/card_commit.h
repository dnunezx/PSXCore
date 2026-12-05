#ifndef PSXCORE_FILEBRIDGE_CARD_COMMIT_H
#define PSXCORE_FILEBRIDGE_CARD_COMMIT_H

/* Run on the file worker, with the bridge lock and a complete staged image. */
int np_commit_physical_card(const char *pending, unsigned char *snapshot, int standard_card);

#endif
