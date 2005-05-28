#ifndef elfload_aspace_h
#define elfload_aspace_h

/* Address spaces */

typedef struct as_section_s {
	unsigned char *start, *end;	/* start & end of this section */
	unsigned int size;		/* Size (end-start)*/
	
	unsigned int flags;
	
	struct as_section_s *next;		/* Next in the list */
} as_section_t;

typedef struct {
	unsigned size;			/* total size of process */
	
	unsigned int num_sects;
	as_section_t *sect;
} aspace_t;

aspace_t *new_aspace(void);
void dump_aspace(aspace_t *as);
int add_sect(aspace_t *as, unsigned char *start, unsigned char *end, unsigned int flags);
void free_aspace(aspace_t *as);


#define AS_FLAG_X	1	/* executable */
#define AS_FLAG_R	2	/* readable */
#define AS_FLAG_W	4	/* writable */
#define AS_FLAG_S	8	/* stack */
#define AS_FLAG_BSS	16	/* BSS */

#endif
