/* 
READ THIS:
All ELF binarys must either be compiled with -fPIC or linked at 0x400000 due to lazyness on my behalf =p

What we do is:
1) load the ELF image through IPC or disk (Finish VFS!)
2) Allocate memory
3) Check it
4) Create the process & detach the memory from ourself
5) ???
6) Profit!

TODO:
Pass arguments (how?)
Relocatables (needed?)
PIEs (special handling needed? btw thats Position Independent Executable, for all you hungry people =P)
Shared libs (scott?)
*/
#include "os.h"
#include "types.h"
#include "malloc.h"
#include "stdio.h"
#include "diag.h"
#include "elfload.h"

#include "elf.h"

/* It seemed neater having a structure, maybe load more than 1 process at a time in future? */
typedef struct {
	unsigned int size;	/* to the nearest page, round up TODO: actually round up =O */
	unsigned char *memory;	/* Must be virt_alloced */
	unsigned int entry;	/* entry point */
	unsigned int cd_size;	/* code & data size, will change with new-kernel (FIXME) */
	unsigned int bss_size;	/* FIXME! assumes bss right after code&data, will change with new-kernel */
	unsigned char *what_virt_alloc_gave_us; /* Was for debugging, needed anymore? */
} elf_exec_t;

/* A request to load an image, maybe a union in future? (IPC vs VFS) */
typedef struct {
	unsigned int size;
} load_request_t;

/* TODO: have this return different things depending on what went wrong */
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
		return 1;
	}
	
	if((ehdr->e_ident[EI_CLASS] != ELFCLASS32) || /* Bits */
	   (ehdr->e_ident[EI_DATA] != ELFDATA2LSB) || /* Endianess */
	   (ehdr->e_ident[EI_VERSION] != EV_CURRENT) || /* Version */
	   (ehdr->e_type != ET_EXEC) || /* object file type */
	   (ehdr->e_machine != EM_386) || /* architecture */
	   (ehdr->e_version != EV_CURRENT) /* Version (again...) */ ) {
			return 1;
	}
	
	/* get entry point */
	elf_image->entry = ehdr->e_entry;
	elf_image->cd_size = 0;
	elf_image->bss_size = 0;
	
	/* !!FIXME!! This assumes code, data & bss all in 1 PT_LOAD
	   Actually... fixing this would probably need better address space handling, gotta wait for new-kernel */
	for(i = 0; i < ehdr->e_phnum; i++) {
		phdr = (Elf32_Phdr *)((elf_image->memory)+(ehdr->e_phoff)+(ehdr->e_phentsize * i));
		
		/* choke on DYNAMIC and SHLIB segments */
		if(phdr->p_type == PT_DYNAMIC || phdr->p_type == PT_SHLIB)
			return -1;
		else if(phdr->p_type == PT_LOAD) { /* LOAD segment */
			if(phdr->p_memsz > phdr->p_filesz) { /* probably contains the BSS */
				elf_image->bss_size = phdr->p_memsz - phdr->p_filesz;
			}
			elf_image->cd_size = phdr->p_filesz;
			return 0;
		}
		/* ignore everything else (FIXME)*/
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
			elf_image.memory = elf_image.what_virt_alloc_gave_us = virt_alloc(MAX_EXE_SIZE); /* Step 2: Allocate memory */
			
			if(!elf_image.memory) {
				/* oh dear... Couldn't allocate memory */
				send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
				continue;
			}
			
			/* receive the image */
			send_ipc(sender, CODE_ELF_ACK, NULL, 0, NULL, 0);
			receive_ipc_from(sender, &code, elf_image.memory, MAX_EXE_SIZE, NULL, 0);
			
			break;
		case CODE_ELF_LOAD_VFS:
			send_ipc(sender, CODE_ELF_NI, NULL, 0, NULL, 0); /* needs VFS */
			continue;
		default:
			printf("ELF: Got bad ipc code %i from 0x%X:0x%X\n", (int)code, (unsigned)sender.pid, (unsigned)sender.tid);
			send_ipc(sender, CODE_ELF_BAD, NULL, 0, NULL, 0);
			continue;
		}
		
		/* Step 3: Check it */
		if(process_elf(&elf_image)) {
			send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
			virt_free(elf_image.what_virt_alloc_gave_us, MAX_EXE_SIZE);
			continue;
		}
		
		/* Step 4: Create the process & detach the memory from ourself so we don't fill up our address space */
		new_process = create_process(elf_image.what_virt_alloc_gave_us, elf_image.cd_size, elf_image.bss_size, (pointer)(elf_image.entry));
		if(new_process.pid != INVALID_PID) {
			printf("created process\n");
			send_ipc(sender, CODE_ELF_OK, &new_process, sizeof(thread_num), NULL, 0);
		} else {
			send_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
		}
		virt_free(elf_image.what_virt_alloc_gave_us, MAX_EXE_SIZE);
	}
}
