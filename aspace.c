#include "types.h"
#include "malloc.h"
#include "string.h"

#include "aspace.h"

/* Blank mALLOC - allocates size memory & zeros it */
static inline void *balloc(size_t size)
{
	void *ret_val = malloc(size);
	
	if(ret_val != NULL)
		memset(ret_val, 0, size);
	
	return ret_val;
}

aspace_t *new_aspace(void)
{
	return (aspace_t *)balloc(sizeof(aspace_t));
}

/* FIXME: lower sections must be added before higher */
int add_sect(aspace_t *as, unsigned char *start, unsigned char *end, unsigned int flags)
{
	section_t *new_sect = (section_t *)balloc(sizeof(section_t));
	section_t *walker;
	
	if(new_sect == NULL) {
		return -1;
	}
	
	if(as->end_sect == NULL) { /* no sections, add one */
		as->end_sect = as->sect = new_sect;
	} else {
		walker = as->end_sect;
		as->end_sect = walker->next = new_sect;
	}
	
	new_sect->start = start;
	new_sect->end = end;
	new_sect->size = end - start;
	new_sect->flags = flags;
	return 0;
}

void free_aspace(aspace_t *as)
{
	section_t *walker1, *walker2;
	if(as->sect == NULL) {
		free(as);
		return;
	}
	
	/* walk down the list, freeing as we go */
	walker2 = as->sect;
	do {
		walker1 = walker2;
		walker2 = walker1->next;
		free(walker1);
	} while(walker2 != NULL);
	free(as);
}
