#ifndef elfload_aspace_h
#define elfload_aspace_h

/* Address spaces */

typedef struct section_s {
	unsigned char *start, *end;	/* start & end of this section */
	unsigned int size;		/* Size (end-start)*/
	
	unsigned int flags;
	
	struct section_s *next;		/* Next in the list */
} section_t;

typedef struct {
	unsigned size;	/* total size of task */
	
	unsigned int num_sects;
	section_t *sect;
	section_t *end_sect;
} aspace_t;

aspace_t *new_aspace(void);
int add_sect(aspace_t *as, unsigned char *start, unsigned char *end, unsigned int flags);
void free_aspace(aspace_t *as);

#endif
