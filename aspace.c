#include "types.h"
#include "malloc.h"
#include "string.h"
#include "diag.h"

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

void dump_aspace(aspace_t *as)
{
	unsigned int i;
	as_section_t *walker = as->num_sects ? as->sect : 0;
	
	printf("\nAddress space dump:\n");
	printf("section start      end        size       flags\n");
	/*	000     0x00000000 0x00000000 0x00000000 0x00000000*/
	for(i = 0; i < as->num_sects; i++) {
		if(!walker) {	/* fewer sections than num_sects says */
			printf("Uhoh\n");
			return;
		}
		printf("%03u\t0x%08X 0x%08X 0x%08X 0x%08X\n", i, (unsigned)walker->start, (unsigned)walker->end, walker->size, walker->flags);
		walker = walker->next;
	}
	printf("\n");
}

int add_sect(aspace_t *as, unsigned char *start, unsigned char *end, unsigned int flags)
{
	as_section_t *new_sect = (as_section_t *)balloc(sizeof(as_section_t));
	as_section_t *walker;
	
	if(new_sect == NULL) {
		return -1;
	}
	
	if(as->num_sects == 0) { /* no sections, add one */
		as->sect = new_sect;
	} else {
		walker = as->sect;
		while(1) { /** !!UNTESTED!! **/
			if(walker->next == NULL)
				break;
			if((walker->end <= start && walker->next->start >= end))
				break;
			walker = walker->next;
		}
		new_sect->next = walker->next;	/* (keep the sections after it) */
		walker->next = new_sect;
	}
	
	new_sect->start = start;
	new_sect->end = end;
	new_sect->size = end - start;
	new_sect->flags = flags;
	as->num_sects++;
	return 0;
}

void free_aspace(aspace_t *as)
{
	as_section_t *walker1, *walker2;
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
