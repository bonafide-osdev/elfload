#ifndef elfload_aspace_h
#define elfload_aspace_h

/* Address spaces: the sections create_process makes a process from */

#include "section_t.h"

typedef struct {
	unsigned size;			/* Total size of process */
	
	unsigned int num_sects;
	section_t *sect;
} aspace_t;

aspace_t *new_aspace(void);
void dump_aspace(aspace_t *as);
/* real_start is malloced (or null for zeroed memory): free_aspace frees it */
int add_sect(aspace_t *as, unsigned char *start, unsigned char *real_start, unsigned int size);
void free_aspace(aspace_t *as);

#endif
