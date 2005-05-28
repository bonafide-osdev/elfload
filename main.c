/* 
READ THIS:
All ELF binarys must either be compiled with -fPIC or linked at 0x400000 due to lazyness on my behalf =p

What we do is:
1) load the ELF image through IPC or disk (Finish VFS!)
2) Allocate memory
3) Check it
4) Create the process & detach the memory from ourself

TODO:
Pass arguments (how?)
PIEs:	objects compiled with gcc -fpic do not need extra work,
	if they are linked with -pie or -pic then they become dynamic files (shared libs) which do need work.
Shared libs (how? shared mem?)

Arguments, idea: Stick them on the end of the image, followed by argv, then argc, pass pointer to argc in esp(?)
*/
#include "os.h"
#include "types.h"
#include "malloc.h"
#include "stdio.h"
#include "diag.h"
#include "elfload.h"
#include "elf.h"
#include "vfs/vfs.h" // for MAX_PATH

#include "aspace.h"

#define PF_STACK 0x100000
#define PF_BSS 0x200000

/* It seemed neater having a structure, maybe load more than 1 process at a time in future? */
/** Alot of this will change with new-kernel **/
typedef struct {
	unsigned int size;	/* on disk size */
	unsigned char *memory;	/* Must be virt_alloced */
	unsigned int entry;	/* entry point */
	unsigned int cd_size;	/* code & data size, !NK! */
	unsigned int bss_size;	/* assumes bss right after code&data, !NK! */
	unsigned char *stack_top;
	aspace_t *as;
} elf_exec_t;

/* A request to load an image, maybe a union in future? (IPC vs VFS) */
typedef struct {
	unsigned int size; /* IPC: size of image, VFS: length of filename */
} load_request_t;

static inline unsigned int flagify(unsigned int flags)
{
	unsigned int ret_val = 0;
	
	if(flags & PF_X) ret_val |= AS_FLAG_X;
	if(flags & PF_R) ret_val |= AS_FLAG_R;
	if(flags & PF_W) ret_val |= AS_FLAG_W;
	if(flags & PF_STACK) ret_val |= AS_FLAG_S;
	if(flags & PF_BSS) ret_val |= AS_FLAG_BSS;
	
	return ret_val;
}

/* The end of a segment, from 0x400000 where the process starts */
static unsigned int seg_end(Elf32_Phdr *phdr, unsigned int size)
{
	return phdr->p_vaddr - 0x400000 + size;
}

static int process_elf(elf_exec_t *elf_image)
{
	Elf32_Ehdr *ehdr;
	Elf32_Phdr *phdr;
	int i;
	
	/* validate ELF header */
	ehdr = (Elf32_Ehdr *)elf_image->memory;
	if((ehdr->e_ident[EI_MAG0] != ELFMAG0) ||
	   (ehdr->e_ident[EI_MAG1] != ELFMAG1) ||
	   (ehdr->e_ident[EI_MAG2] != ELFMAG2) ||
	   (ehdr->e_ident[EI_MAG3] != ELFMAG3)) {
		return -1;
	}
	
	if((ehdr->e_ident[EI_CLASS] != ELFCLASS32) ||	/* Bits */
	   (ehdr->e_ident[EI_DATA] != ELFDATA2LSB) ||	/* Endianess */
	   (ehdr->e_ident[EI_VERSION] != EV_CURRENT) ||	/* Version */
	   (ehdr->e_machine != EM_386) ||		/* architecture */
	   (ehdr->e_version != EV_CURRENT)) {		/* Version (again...) */
			return -2;
	}
	
	/* object file type */
	switch(ehdr->e_type) {
		case ET_EXEC:
			break;
		default:
			return -3;
	}
	
	/* get entry point */
	elf_image->entry = ehdr->e_entry;
	elf_image->cd_size = 0;
	elf_image->bss_size = 0;
	
	/* reset initialised size */
	elf_image->cd_size = 0;
	
	for(i = 0; i < ehdr->e_phnum; i++) {
		phdr = (Elf32_Phdr *)(elf_image->memory + ehdr->e_phoff + (ehdr->e_phentsize * i));
		
		switch(phdr->p_type) {
		/* ignore NULL, NOTE and PHDR segments*/
		case PT_NULL:
		case PT_NOTE:
		case PT_PHDR:
			break;
			
		/* LOAD segment */
		case PT_LOAD:
			if(phdr->p_flags & PF_BSS) {
				elf_image->bss_size = phdr->p_memsz; /** OLD **/
				add_sect(elf_image->as, (unsigned char *)phdr->p_vaddr, 
					 (unsigned char *)((phdr->p_vaddr)+(phdr->p_memsz)), flagify(phdr->p_flags));
				break;
			}
			if(phdr->p_flags & PF_STACK) {
				/* the stack is part of the code & data the process gets (OLD) */
				if(seg_end(phdr, phdr->p_memsz) > elf_image->cd_size)
					elf_image->cd_size = seg_end(phdr, phdr->p_memsz);
				add_sect(elf_image->as, (unsigned char *)phdr->p_vaddr, 
					 (unsigned char *)((phdr->p_vaddr)+(phdr->p_memsz)), flagify(phdr->p_flags));
				elf_image->stack_top = (unsigned char *)((phdr->p_vaddr)+(phdr->p_memsz));
				break;
			}
			/* The file is copied from its start to 0x400000, so each
			   segment must be at its file offset from there */
			if(phdr->p_vaddr - phdr->p_offset != 0x400000)
				return -5;
			/* everything else: the code & data copied is to the end of the last (OLD) */
			if(seg_end(phdr, phdr->p_filesz) > elf_image->cd_size)
				elf_image->cd_size = seg_end(phdr, phdr->p_filesz);
			add_sect(elf_image->as, (unsigned char *)phdr->p_vaddr, 
				 (unsigned char *)((phdr->p_vaddr)+(phdr->p_memsz)), flagify(phdr->p_flags));
			break;
		
		/* choke on INTERP, DYNAMIC and SHLIB segments */
		case PT_INTERP:
		case PT_DYNAMIC:
		case PT_SHLIB:
			return -4;
		default: /* ignore everything else (TODO: Handle them)*/
			break;
		}
	}
	return 0;
}

void entry(void)
{
	u32 code;
	load_request_t *buffer = (load_request_t *)malloc(sizeof(load_request_t)); 
	thread_num sender, new_process;
	
	elf_exec_t elf_image;
	
	set_ipc_name("ELFloader");
	
	while(1) {
		/* Step 1: load the ELF image through IPC or disk */
		receive_ipc(&sender, &code, buffer, sizeof(load_request_t), NULL, 0);
		switch(code) {
		case CODE_ELF_LOAD_IPC:
			if(buffer->size > MAX_EXE_SIZE) {
				/* image is too big */
				send_ipc(sender, CODE_ELF_BAD, NULL, 0, NULL, 0);
				continue;
			}
			elf_image.size = buffer->size;
			elf_image.memory = virt_alloc(MAX_EXE_SIZE); /* Step 2: Allocate memory */
			
			if(!elf_image.memory) {
				/* oh dear... Couldn't allocate memory */
				send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
				continue;
			}
			
			elf_image.as = new_aspace();
			if(!elf_image.as) {
				/* oh dear... Couldn't allocate memory */
				send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
				virt_free(elf_image.memory, MAX_EXE_SIZE);
				continue;
			}
			
			/* receive the image */
			send_ipc(sender, CODE_ELF_ACK, NULL, 0, NULL, 0);
			receive_ipc_from(sender, &code, elf_image.memory, MAX_EXE_SIZE, NULL, 0);
			
			break;
		case CODE_ELF_LOAD_VFS:
		{
			/* the file name's length, then the name */
			if(buffer->size == 0 || buffer->size > MAX_PATH) {
				send_ipc(sender, CODE_ELF_BAD, NULL, 0, NULL, 0);
				continue;
			}
			char *filename = (char *)malloc(buffer->size + 1);
			if(!filename) {
				send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
				continue;
			}
			
			send_ipc(sender, CODE_ELF_ACK, NULL, 0, NULL, 0);
			receive_ipc_from(sender, &code, filename, buffer->size, NULL, 0);
			filename[buffer->size] = '\0';
			
			/* Open it & get the size, TODO: stat() */
			FILE *file = fopen(filename, "rb");
			free(filename);
			if(!file) {
				send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
				continue;
			}
			fseek(file, 0, SEEK_END);
			long fsize = ftell(file);
			rewind(file);
			if(fsize <= 0 || (unsigned long)fsize > MAX_EXE_SIZE) {
				/* empty, unreadable or too big */
				fclose(file);
				send_ipc(sender, CODE_ELF_BAD, NULL, 0, NULL, 0);
				continue;
			}
			
			/* Step 2: Allocate memory, as for an image sent by IPC */
			elf_image.size = (unsigned int)fsize;
			elf_image.memory = virt_alloc(MAX_EXE_SIZE);
			if(!elf_image.memory) {
				/* oh dear... Couldn't allocate memory */
				fclose(file);
				send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
				continue;
			}
			
			elf_image.as = new_aspace();
			if(!elf_image.as) {
				/* oh dear... Couldn't allocate memory */
				fclose(file);
				send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
				virt_free(elf_image.memory, MAX_EXE_SIZE);
				continue;
			}
			
			/* read in the whole file: it is then checked and loaded as an IPC image is */
			size_t got = fread(elf_image.memory, 1, (size_t)fsize, file);
			fclose(file);
			if(got != (size_t)fsize) {
				send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
				free_aspace(elf_image.as);
				virt_free(elf_image.memory, MAX_EXE_SIZE);
				continue;
			}
			break;
		}
		default:
			printf("ELF: Got bad ipc code %i from 0x%X:0x%X\n", (int)code, (unsigned)sender.pid, (unsigned)sender.tid);
			send_ipc(sender, CODE_ELF_BAD, NULL, 0, NULL, 0);
			continue;
		}
		
		/* Step 3: Check it */
		if(process_elf(&elf_image)) {
			send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
			virt_free(elf_image.memory, MAX_EXE_SIZE);
			continue;
		}
		
		/* Step 4: Create the process & detach the memory from ourself so we don't fill up our address space */
		{
			/* The image, copied to 0x400000, then the bss's pages
			   after its pages (as create_process took them before svn
			   r670; r675 rewrote this) */
			section_t sections[2];
			pointer cd_pages = (elf_image.cd_size + 4095) & ~(pointer)4095;
			sections[0].virt_start = (unsigned char *)0x400000;
			sections[0].real_start = elf_image.memory;
			sections[0].size = elf_image.cd_size;
			sections[0].next = &sections[1];
			sections[1].virt_start = (unsigned char *)(0x400000 + cd_pages);
			sections[1].real_start = NULL;
			sections[1].size = (elf_image.bss_size + 4095) & ~4095u;
			sections[1].next = NULL;
			new_process = create_process(sections, (pointer)(elf_image.entry));
		}
		if(new_process.pid != INVALID_PID) {
			printf("created process 0x%X:0x%X, size %x/%x\n", (unsigned)new_process.pid, (unsigned)new_process.tid, (unsigned)elf_image.cd_size, (unsigned)elf_image.bss_size);
			send_ipc(sender, CODE_ELF_OK, &new_process, sizeof(thread_num), NULL, 0);
			dump_aspace(elf_image.as);
		} else {
			send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
		}
		free_aspace(elf_image.as);
		virt_free(elf_image.memory, MAX_EXE_SIZE);
	}
}
