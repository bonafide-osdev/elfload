#include "malloc.h"
#include "stdio.h"

#include "aspace.h"

aspace_t *new_aspace(void)
{
	return (aspace_t *)calloc(sizeof(aspace_t), 1);
}

void dump_aspace(aspace_t *as)
{
	unsigned int i;
	section_t *walker = as->num_sects ? as->sect : 0;
	
	printf("\nAddress space dump:\n");
	printf("section start      real start size       next\n");
	/*	000     0x00000000 0x00000000 0x00000000 0x00000000 */
	for(i = 0; i < as->num_sects; i++) {
		printf("%03u\t0x%08X 0x%08X 0x%08X 0x%08X\n", i, (unsigned)walker->virt_start,
			(unsigned)walker->real_start, walker->size, (unsigned)walker->next);
		walker = walker->next;
	}
	printf("\n");
}

int add_sect(aspace_t *as, unsigned char *start, unsigned char *real_start, unsigned int size)
{
	if(!as) {
		return -1;
	}
	section_t *new_sect = (section_t *)calloc(sizeof(section_t), 1);
	section_t *walker;
	
	if(new_sect == NULL) {
		return -1;
	}
	
	if(as->num_sects == 0) { /* no sections, add one */
		as->sect = new_sect;
	} else {
		walker = as->sect;
		while(walker->next != NULL)
			walker = walker->next;
		walker->next = new_sect;
	}
	
	new_sect->virt_start = start;
	new_sect->real_start = real_start;
	new_sect->size = size;
	as->num_sects++;
	as->size += size;
	return 0;
}

void free_aspace(aspace_t *as)
{
	section_t *walker, *next;

	if(as == NULL)
		return;
	
	/* walk down the list, freeing as we go (svn's read each one's next
	   after freeing it) */
	for(walker = as->sect; walker != NULL; walker = next) {
		next = walker->next;
		free(walker->real_start);
		free(walker);
	}
	free(as);
}
