/* Stormless MPQ sample code by Tom Amigo (http://www.angelfire.com/sc/mpq/, 2000),
 * as adapted by Paul Siramy for win_ds1edit. See NOTICE at the repository root
 * for attribution and license status. */

#ifdef WIN32
   #pragma warning (push)
   #pragma warning (disable  :  4057 )
#endif

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "mpqtypes.h"
#include "Dclib.h"
#include "MpqView.h"
#include "platform.h"

#include "structs.h"
#include "error.h"


extern UInt32 ExtWavUnp1 (UInt32,UInt32,UInt32,UInt32); // Call for metod: 0x01
extern UInt32 ExtWavUnp2 (UInt32,UInt32,UInt32,UInt32); // Call for metod: 0x40
extern UInt32 ExtWavUnp3 (UInt32,UInt32,UInt32,UInt32); // Call for metod: 0x80

/* The WAVE decompressors carry addresses in UInt32 (see src/mpq/Wav_unp.c),
 * so they can only run where a pointer is four bytes wide. Extracting a WAVE
 * member on a 64-bit build would truncate the buffer addresses and corrupt the
 * heap, so refuse instead. ds1edit itself never requests one -- it reads DS1,
 * DT1, DC6, DCC, PAL and TXT. */
#define MPQ_WAV_UNP_USABLE  (sizeof(void *) == sizeof(UInt32))

static void mpq_wav_unsupported(const char *which)
{
   fprintf(stderr,
           "MPQ: %s (WAVE) decompression needs 32-bit pointers; "
           "skipping this file on a 64-bit build.\n", which);
   fflush(stderr);
}


//  declaration of functions
int    test_prepare_archive (void);
DWORD  test_tell_entry      (char * filename);

void   BuildBaseMassive     (void);
int    InitializeLocals     (void);
void   FreeLocals           (void);
DWORD  Crc                  (char * string, DWORD * massive_base, DWORD massive_base_offset);
void   Decode               (DWORD * data_in, DWORD * massive_base, DWORD crc, DWORD lenght);
UInt16 read_data            (UInt8 * buffer, UInt16 size, void  * crap);
void   write_data           (UInt8 * buffer, UInt16 size, void  * crap);
int    ExtractToMem         (void * mp_new, DWORD entry);

/* The DCL explode callbacks' context. Both ends are bounded: the input is one
 * sector, the output one sector-sized buffer, and a stream that asks for more
 * than either holds sets `overflow` instead of reading or writing past it. */
typedef struct params
{
   const UInt8 *buf_in;
   const UInt8 *in_end;
   UInt8 *buf_out;
   UInt8 *out_end;
   int overflow;
} params;

/* Sizes of the work areas InitializeLocals() carves out of global_buffer. */
#define MPQ_SECTOR_SIZE     0x1000u                     /* read_buffer, write_buffer */
#define MPQ_FILE_HEADER_MAX ((0x60000u - 0x6000u) / 4u) /* DWORDs in file_header */

GLB_MPQ_S * glb_mpq = NULL; // pointer to current mpq file structure


// ==========================================================================
// read from mod directory, NOT from a mpq
int mod_load_in_mem(
   char * moddir,
   char * filename,
   void ** buffer,
   long * buf_len,
   int output
)
{
   FILE * in        = NULL;
   long size        = 0;
   char strtmp[1024] = "";


   // init
   * buffer  = (void *) NULL;
   * buf_len = 0;

   // open file
   if (moddir == NULL)
      return -1;
   snprintf(strtmp, sizeof(strtmp), "%s%s%s", moddir, DS1_SEP_STR, filename);
   ds1_path_normalize(strtmp);
   in = fopen(strtmp, "rb");

   // Fallback: if filename starts with "Data\" (or "Data/"), the moddir
   // may already be rooted INSIDE Data (a common convention, e.g.
   // mod_dir = "D:\mods\mymod\data"). Try once more with the prefix
   // stripped so overlay reads succeed in that layout.
   if (in == NULL && filename != NULL
       && (strnicmp(filename, "Data\\", 5) == 0
           || strnicmp(filename, "Data/", 5) == 0))
   {
      snprintf(strtmp, sizeof(strtmp), "%s%s%s", moddir, DS1_SEP_STR, filename + 5);
      ds1_path_normalize(strtmp);
      in = fopen(strtmp, "rb");
   }

   if (in == NULL)
      return -1; // not read

   // get size, for malloc()
   fseek(in, 0, SEEK_END);
   size = ftell(in) + 1;
   fseek(in, 0, SEEK_SET);
   * buffer = (void *) malloc(size);
   if (* buffer == NULL)
   {
      fclose(in);
      sprintf(strtmp, "not enough mem (%li bytes) for %s (from Mod Directory)",
         size, filename);
      ds1edit_error(strtmp);
   }
   size--;
   * buf_len = size;

   // copy the file in mem
   fread(* buffer, size, 1, in);
   * ( ((char *) (* buffer)) + size) = 0;

   //end
   if (output)
      printf("ok (%li bytes)", size);
   fclose(in);
   return 0; // not equal to -1 means it's ok
}

   
// ==========================================================================
void mpq_batch_open(char * mpqname)
{
   char strtmp[512];
   FILE *fp;

   // in case
   if (glb_mpq == NULL)
   {
      sprintf(strtmp, "mpq_batch_open_mpq() : pointer glb_mpq == NULL");
      ds1edit_error(strtmp);
   }
   if (glb_mpq->is_open != FALSE)
   {
      sprintf(strtmp, "mpq_batch_open_mpq() : glb_mpq->is_open != FALSE");
      ds1edit_error(strtmp);
   }
   if (mpqname == NULL)
   {
      sprintf(strtmp, "mpq_batch_open_mpq() : mpqname == NULL");
      ds1edit_error(strtmp);
   }

   // open mpq
   fp = fopen(mpqname, "rb");
   if (!fp)
   {
      snprintf(strtmp, sizeof(strtmp), "\nmpq_batch_open_mpq() :  can't open %s", mpqname);
      ds1edit_error(strtmp);
   }

   // prepare mpq to be read
   if (mpq_batch_open_stream(fp, mpqname) != 0)
      exit(DS1ERR_INITMPQ);
}


// ==========================================================================
// Open an archive that is already open as `fp` into glb_mpq. `mpqname` only
// names it in messages. Takes `fp`: it is closed here on failure and by
// mpq_batch_close() after success. Returns 0, or -1 when the stream is not
// an MPQ this reader can use (nothing is left allocated or open).
int mpq_batch_open_stream(FILE *fp, const char *mpqname)
{
   if (fp == NULL)
      return -1;
   if (glb_mpq == NULL || glb_mpq->is_open != FALSE || mpqname == NULL)
   {
      fclose(fp);
      return -1;
   }

   /* Compression method bits we know how to invert. 0x02 (Zlib) was
    * added when we discovered D2 uses it for (listfile) -- before
    * the addition every Zlib block fell through every if-branch in
    * ExtractToMem and the output stayed uninitialised. */
   glb_mpq->avail_metods[0] = 0x08;
   glb_mpq->avail_metods[1] = 0x01;
   glb_mpq->avail_metods[2] = 0x40;
   glb_mpq->avail_metods[3] = 0x80;
   /* avail_metods is fixed-size [4] in the struct; the iteration
    * counter only looks at those four slots. 0x02 is handled
    * unconditionally inside the if(metod&0x02) branch and is
    * effectively always solo for D2's use cases. */

   snprintf(glb_mpq->file_name, sizeof(glb_mpq->file_name), "%s", mpqname);
   glb_mpq->fpMpq = fp;

   // prepare mpq to be read (closes fp on failure)
   if (test_prepare_archive())
   {
      glb_mpq->fpMpq = NULL;
      return -1;
   }

   // flag this mpq to have some memory to free at exit
   glb_mpq->is_open = TRUE;
   return 0;
}


// ==========================================================================
int mpq_batch_load_in_mem(char * filename, void ** buffer, long * buf_len,
                          int output)
{
   DWORD entry, size_unpack;
   void * mp_new;
   char *slot;
   char strtmp[256];
   
   // in case
   if (glb_mpq == NULL)
   {
      sprintf(strtmp, "mpq_batch_load_in_mem_mpq() : pointer glb_mpq == NULL");
      ds1edit_error(strtmp);
   }
   if (glb_mpq->is_open == FALSE)
   {
      sprintf(strtmp, "mpq_batch_load_in_mem_mpq() : glb_mpq->is_open == FALSE");
      ds1edit_error(strtmp);
   }
   if (filename == NULL)
   {
      sprintf(strtmp, "mpq_batch_load_in_mem_mpq() : filename == NULL");
      ds1edit_error(strtmp);
   }
   if (strlen(filename) == 0)
   {
      sprintf(strtmp, "mpq_batch_load_in_mem_mpq() : strlen(filename) == 0");
      ds1edit_error(strtmp);
   }

   // let's go
   entry = test_tell_entry(filename);
   if (entry == (DWORD)-1)
      return -1;

   /* The hash table comes from the file: an entry that names no block
    * (deleted, or simply corrupt) is a file this archive does not have. */
   if (entry >= glb_mpq->count_files)
      return -1;
   slot = glb_mpq->filename_table + ((size_t)entry * MPQTYPES_MAX_PATH);
   strncpy(slot, filename, MPQTYPES_MAX_PATH - 1);
   slot[MPQTYPES_MAX_PATH - 1] = 0;
   glb_mpq->identify_table[entry] |= 0x1;

   size_unpack = glb_mpq->block_table[(size_t)entry * 4 + 2];
   if (size_unpack > (DWORD)MPQ_FILE_HEADER_MAX * MPQ_SECTOR_SIZE)
      return -1; // more than the sector table could ever describe

   // load the file into memory
   mp_new = (void *)malloc(size_unpack > 0 ? size_unpack : 1);
   if (mp_new == NULL)
   {
      snprintf(strtmp, sizeof(strtmp),
               "mpq_batch_load_in_mem() : not enough memory for %lu bytes\n",
               (unsigned long)size_unpack);
      ds1edit_error(strtmp);
   }
   if (ExtractToMem(mp_new, entry) != 0)
   {
      free(mp_new);
      return -1;
   }
   *buffer = mp_new;
   *buf_len = (long)size_unpack;
   if (output)
      printf("ok (%lu bytes)", (unsigned long)size_unpack);
   return (int)entry;
}


// ==========================================================================
void mpq_batch_close()
{
   if (glb_mpq->fpMpq != NULL)
      fclose(glb_mpq->fpMpq);
   glb_mpq->fpMpq = NULL;
   FreeLocals();
   glb_mpq->is_open = FALSE;
}

/* fread of `count` DWORDs at archive offset `pos`: 0 unless every one of
 * them lies inside the archive and was read. */
static int mpq_read_dwords_at(DWORD *dst, uint64_t pos, uint64_t count)
{
   if (pos > glb_mpq->archive_len || count > (glb_mpq->archive_len - pos) / 4)
      return 0;
   if (fseek(glb_mpq->fpMpq, (long)pos, SEEK_SET) != 0)
      return 0;
   return fread(dst, sizeof(DWORD), (size_t)count, glb_mpq->fpMpq) == (size_t)count;
}


// ==========================================================================
// open and prepare the archive
int test_prepare_archive(void)
{
	DWORD	mpq_header[2] = {0x1a51504d, 0x00000020};
	DWORD	detected = 0;
	DWORD	tmp;
    DWORD hdr[4];
    long file_len;
    uint64_t left;
    char name_htable[] = "(hash table)";
    char name_btable[] = "(block table)";

    glb_mpq->hash_table = NULL;
    glb_mpq->block_table = NULL;
    glb_mpq->filename_table = NULL;
    glb_mpq->identify_table = NULL;
    glb_mpq->global_buffer = NULL;

    // every offset below is checked against the size of the archive
    if (fseek(glb_mpq->fpMpq, 0, SEEK_END) != 0 || (file_len = ftell(glb_mpq->fpMpq)) < 0 ||
        (uint64_t)file_len > 0xFFFFFFFFu || fseek(glb_mpq->fpMpq, 0, SEEK_SET) != 0)
    {
       printf("\nError: can't determine the size of \'%s\'", glb_mpq->file_name);
       fclose(glb_mpq->fpMpq);
       return -1;
    }
    glb_mpq->archive_len = (DWORD)file_len;

    // search in the mpq the bytes 4D 50 51 1A 20 00 00 00
    //     = search the string : "MPQ" + 0x1A + " " + 0x00 + 0x00 + 0x00
    while (fread(&tmp, sizeof(DWORD), 1, glb_mpq->fpMpq))
    {
       if (mpq_header[0] == tmp)
       {
          if (fread(&tmp, sizeof(DWORD), 1, glb_mpq->fpMpq) == 1 && mpq_header[1] == tmp)
          {
             detected = 1;
             break;
          }
       }
    }
    if (!detected)
    {
       printf("\nError: File \'%s\' is not a valid MPQ archive", glb_mpq->file_name);
       fclose(glb_mpq->fpMpq);
       return -1;
    }

   // found the start of mpq infos in the archive
   // it might be the start of archive
	glb_mpq->offset_mpq = ftell(glb_mpq->fpMpq) - 8;

    // the rest of the 32-byte header: length of the MPQ data, (skip 4 bytes),
    // hash table offset, block table offset, hash entries, block entries
    if (!mpq_read_dwords_at(&glb_mpq->lenght_mpq_part, (uint64_t)glb_mpq->offset_mpq + 8, 1) ||
        !mpq_read_dwords_at(hdr, (uint64_t)glb_mpq->offset_mpq + 16, 4))
    {
       printf("\nError: \'%s\' ends inside its MPQ header", glb_mpq->file_name);
       fclose(glb_mpq->fpMpq);
       return -1;
    }
    glb_mpq->offset_htbl = hdr[0];
    glb_mpq->offset_btbl = hdr[1];

    /* Both tables must lie inside the archive (16 bytes an entry), and the
    * hash lookup masks with entries - 1, so their count is a power of two. */
    left = (uint64_t)glb_mpq->archive_len - glb_mpq->offset_mpq;
    if (hdr[2] == 0 || (hdr[2] & (hdr[2] - 1)) != 0 || glb_mpq->offset_htbl > left ||
        hdr[2] > (left - glb_mpq->offset_htbl) / 16 || glb_mpq->offset_btbl > left ||
        hdr[3] > (left - glb_mpq->offset_btbl) / 16)
    {
       printf("\nError: \'%s\' has hash/block tables outside the archive", glb_mpq->file_name);
       fclose(glb_mpq->fpMpq);
       return -1;
    }

    // lengths of the tables, in DWORDs (4 per entry)
    glb_mpq->lenght_htbl = hdr[2] * 4;
    glb_mpq->count_files = hdr[3];
    glb_mpq->lenght_btbl = hdr[3] * 4;

    // prepare Crc
    BuildBaseMassive();
    if (InitializeLocals())
    {
       FreeLocals();
       fclose(glb_mpq->fpMpq);
       return -2;
    }

    // read hash table, then block table
    if (!mpq_read_dwords_at(glb_mpq->hash_table,
                            (uint64_t)glb_mpq->offset_mpq + glb_mpq->offset_htbl,
                            glb_mpq->lenght_htbl) ||
        !mpq_read_dwords_at(glb_mpq->block_table,
                            (uint64_t)glb_mpq->offset_mpq + glb_mpq->offset_btbl,
                            glb_mpq->lenght_btbl))
    {
       printf("\nError: can't read the tables of \'%s\'", glb_mpq->file_name);
       FreeLocals();
       fclose(glb_mpq->fpMpq);
       return -1;
    }


   // calculate crc of "(hash table)", then decode its datas
   tmp=Crc(name_htable,glb_mpq->massive_base,0x300);
	Decode(glb_mpq->hash_table,glb_mpq->massive_base,tmp,glb_mpq->lenght_htbl);
   
   // calculate crc of "(block table)", then decode its datas
	tmp=Crc(name_btable,glb_mpq->massive_base,0x300);
	Decode(glb_mpq->block_table,glb_mpq->massive_base,tmp,glb_mpq->lenght_btbl);
 
   // end
	return 0;
}

// ==========================================================================
// search which entry in the archive is the file
DWORD test_tell_entry(char * filename)
{
   DWORD scrc1, scrc2, scrc3, pointer_ht;

   scrc1 = Crc(filename, glb_mpq->massive_base, 0);
   scrc2 = Crc(filename, glb_mpq->massive_base, 0x100);
   scrc3 = Crc(filename, glb_mpq->massive_base, 0x200);
   pointer_ht = (scrc1 & (glb_mpq->lenght_htbl/4-1) ) * 4;
   for(; pointer_ht<glb_mpq->lenght_htbl; pointer_ht += 4)
   {
      if( (* (glb_mpq->hash_table+pointer_ht)   == scrc2) &&
          (* (glb_mpq->hash_table+pointer_ht+1) == scrc3)
      )
         return * (glb_mpq->hash_table + pointer_ht + 3);
   }
   return (DWORD) -1;
}


/******************************************************************************
*
*	FUNCTION:	InitializeLocals() - Allocation of memory for hash_table,block_table,
*                                    filename_table,identify_table and working buffers 
*                                    to decompress files
*				                      
******************************************************************************/
int InitializeLocals()
{
   glb_mpq->global_buffer = (UInt8 *) malloc(0x60000); // Allocation 384 KB for global_buffer
	if(!glb_mpq->global_buffer) {
		printf("\nError! Insufficient memory");
		return -1;
	}
	glb_mpq->read_buffer_start=glb_mpq->global_buffer;					// 4 KB for read_buffer
	glb_mpq->write_buffer_start=glb_mpq->global_buffer+0x1000;			// 4 KB for write_buffer
	glb_mpq->explode_buffer=glb_mpq->global_buffer+0x2000;				// 16 KB for explode_buffer
	glb_mpq->file_header=(DWORD *)(glb_mpq->global_buffer+0x6000);		// 360 KB for file_header (max size of unpacked file can't exceed 360 MB)

    /* An archive may hold no files: allocate at least one byte so that is
	 * not mistaken for running out of memory. */
    glb_mpq->hash_table = (DWORD *)malloc(glb_mpq->lenght_htbl * sizeof(DWORD) + 1);
    glb_mpq->block_table = (DWORD *)malloc(glb_mpq->lenght_btbl * sizeof(DWORD) + 1);
    glb_mpq->filename_table = (char *)calloc(glb_mpq->lenght_btbl / 4 + 1, MPQTYPES_MAX_PATH);
    glb_mpq->identify_table = (char *)calloc(glb_mpq->lenght_btbl / 4 + 1, sizeof(char));
    if (glb_mpq->hash_table && glb_mpq->block_table && glb_mpq->filename_table &&
        glb_mpq->identify_table)
       return 0;
    else
    {
       printf("\nError! Insufficient memory");
       return -1;
    }
}

/******************************************************************************
*
*	FUNCTION:	FreeLocals() - free memory
*				                      
******************************************************************************/
void FreeLocals()
{
   free(glb_mpq->global_buffer);
   free(glb_mpq->hash_table);
   free(glb_mpq->block_table);
   free(glb_mpq->filename_table);
   free(glb_mpq->identify_table);
   glb_mpq->global_buffer = NULL;
   glb_mpq->read_buffer_start = NULL;
   glb_mpq->write_buffer_start = NULL;
   glb_mpq->explode_buffer = NULL;
   glb_mpq->file_header = NULL;
   glb_mpq->hash_table = NULL;
   glb_mpq->block_table = NULL;
   glb_mpq->filename_table = NULL;
   glb_mpq->identify_table = NULL;
   return;
}

/******************************************************************************
*
*	FUNCTION:	BuildBaseMassive() - fill massive_base
*
******************************************************************************/
void BuildBaseMassive()
{
	DWORD	s1;
	int	i,j;
	ldiv_t divres;

	divres.rem=0x100001;
	for(i=0;i<0x100;i++) {
		for(j=0;j<5;j++) {
			divres=ldiv(divres.rem*125+3,0x002AAAAB);
			s1=(divres.rem&0xFFFFL)<<0x10;
			divres=ldiv(divres.rem*125+3,0x002AAAAB);
			s1=s1|(divres.rem&0xFFFFL);
			glb_mpq->massive_base[i+0x100*j]=s1;
		}
	}
	return;
}

/******************************************************************************
*
*	FUNCTION:	Crc(char *,DWORD *,DWORD) - calculate crc
*
******************************************************************************/
DWORD Crc(char *string,DWORD *massive_base,DWORD massive_base_offset)
{
   /* unsigned: a name byte above 0x7F must index the table, not read before it */
   unsigned char byte;
   DWORD crc = 0x7fed7fed;
   DWORD s1 = 0xEEEEEEEE;

   byte = (unsigned char)*string;
   while (byte)
   {
      if (byte > 0x60 && byte < 0x7B)
         byte -= 0x20;
      crc = *(massive_base + massive_base_offset + byte) ^ (crc + s1);
      s1 += crc + (s1 << 5) + byte + 3;
      string++;
      byte = (unsigned char)*string;
   }
 return crc;
}

/******************************************************************************
*
*	FUNCTION:	read_data(UInt8 *,UInt16,void *) (called by explode)
*
******************************************************************************/
UInt16 read_data(UInt8 *buffer,UInt16 size,void *crap)
{
	params *param=(params *)crap;
    size_t left = (size_t)(param->in_end - param->buf_in);

    if (size > left)
       size = (UInt16)left; // the sector ends here: explode sees end of input
    memcpy(buffer, param->buf_in, size);
    param->buf_in += size;
    return size;
}
/******************************************************************************
*
*	FUNCTION:	write_data(UInt8 *,UInt16,void *) (called by explode)
*
******************************************************************************/
void write_data(UInt8 *buffer,UInt16 size,void *crap)
{
	params *param=(params *)crap;
    size_t room = (size_t)(param->out_end - param->buf_out);

    if (size > room)
    {
       param->overflow = 1; // more output than one sector: corrupt stream
       size = (UInt16)room;
    }
    memcpy(param->buf_out, buffer, size);
    param->buf_out += size;
    glb_mpq->lenght_write += size;
}


/******************************************************************************
*
*	FUNCTION:	Decode(DWORD *,DWORD *,DWORD,DWORD) - decode data
*
******************************************************************************/
void Decode(DWORD *data_in, DWORD *massive_base, DWORD crc, DWORD lenght)
{
 DWORD	i,dec;
 DWORD	s1=0xEEEEEEEE;
 for(i=0;i<lenght;i++) {
	s1+=*(massive_base+0x400+(crc&0xFFL));
	dec=*(data_in+i)^(s1+crc);
	s1+=dec+(s1<<5)+3;
	*(data_in+i)=dec;
	crc=(crc>>0x0b)|(0x11111111+((crc^0x7FFL)<<0x15));
 }
 return;
}

/******************************************************************************
*
*	FUNCTION:	GetUnknowCrc(DWORD) - calculate crc for file without name
*
******************************************************************************/
DWORD GetUnknowCrc(DWORD entry)
{
   DWORD tmp, i, j, coded_dword, crc_file = 0;
   DWORD flag, size_unpack, num_block, offset_body;
   DWORD sign_riff1 = 0x46464952; // 'RIFF'
   DWORD sign_riff3 = 0x45564157; // 'WAVE'
   DWORD sign_mpq1 = 0x1a51504d;  // 'MPQ'
   DWORD sign_mpq2 = 0x00000020;
   uint64_t body;

   offset_body = *(glb_mpq->block_table + entry * 4); // get offset of analized file
   flag = *(glb_mpq->block_table + entry * 4 + 3);    // get flag of analized file
   body = (uint64_t)glb_mpq->offset_mpq + offset_body;
   if (!mpq_read_dwords_at(&coded_dword, body, 1)) // read first coded dword from file
      return 0;

   if (flag & 0x200 || flag & 0x100)
   {                                                         // IF FILE PACKED:
      size_unpack = *(glb_mpq->block_table + entry * 4 + 2); // . get size of unpacked file
      if (size_unpack == 0 || (size_unpack - 1) / 0x1000 > MPQ_FILE_HEADER_MAX - 2)
         return 0; // . no sector table, or one file_header can't hold
      num_block = (size_unpack - 1) / 0x1000 + 2; // . calculate lenght of file header
      for (j = 0; j <= 0xff; j++)
      { // . now we're gonna find crc_file of 0x100 possible variants
         crc_file = ((num_block * 4) ^ coded_dword) - 0xeeeeeeee -
                    *(glb_mpq->massive_base + 0x400 + j); // . calculate possible crc
         if ((crc_file & 0xffL) == j)
         { // . IF FIRST CHECK is succesfull - do second one
            if (!mpq_read_dwords_at(glb_mpq->file_header, body, num_block)) // . read file header
               return 0;
            Decode(glb_mpq->file_header, glb_mpq->massive_base, crc_file,
                   num_block);   // . decode file header with possible crc
            tmp = num_block * 4; // . tmp = size header (bytes)
            if (tmp == *glb_mpq->file_header)
            { // . IF SECOND CHECK is succesfull - do third one
               for (i = 0; i < num_block - 1; i++)
               {
                  tmp += *(glb_mpq->file_header + i + 1) - *(glb_mpq->file_header + i);
                  if (*(glb_mpq->file_header + i + 1) - *(glb_mpq->file_header + i) > 0x1000)
                  {
                     tmp = 0xffffffff;
                     break;
                  }
               }
               if (tmp != 0xffffffff)
               {              // . IF THIRD CHECK is succesfull
                  crc_file++; // . great! we got right crc_file
                  break;
               }
            }
         }
         crc_file = 0; // . if its impossible to get right crc return 0
      }
   }
   else
   { // IF FILE IS NOT PACKED:
      for (j = 0; j <= 0xff; j++)
      { // Calculate crc as if it was WAV FILE
         crc_file = (sign_riff1 ^ coded_dword) - 0xeeeeeeee -
                    *(glb_mpq->massive_base + 0x400 + j); // . calculate possible crc
         if ((crc_file & 0xff) == j)
         { // . IF FIRST CHECK is succesfull - do second one
            if (!mpq_read_dwords_at(glb_mpq->file_header, body, 3)) // . read file file_header
               return 0;
            Decode(glb_mpq->file_header, glb_mpq->massive_base, crc_file,
                   3); // . decode file file_header with possible crc
            if (sign_riff1 == *glb_mpq->file_header)
            {
               if (sign_riff3 == *(glb_mpq->file_header +
                                   2)) // . IF SECOND CHECK is succesfull - we got right crc
                  break;
            }
         }
         crc_file = 0; // . if its impossible to get right crc return 0
      }
      if (!crc_file)
      { // Calculate crc as if it was MPQ FILE
         for (j = 0; j <= 0xff; j++)
         {
            crc_file =
               (sign_mpq1 ^ coded_dword) - 0xeeeeeeee - *(glb_mpq->massive_base + 0x400 + j);
            if ((crc_file & 0xffL) == j)
            {
               if (!mpq_read_dwords_at(glb_mpq->file_header, body, 2))
                  return 0;
               Decode(glb_mpq->file_header, glb_mpq->massive_base, crc_file, 2);
               if (sign_mpq1 == *glb_mpq->file_header)
               {
                  if (sign_mpq2 == *(glb_mpq->file_header + 1))
                     break;
               }
            }
            crc_file = 0;
         }
      }
   }
   return crc_file;
}

/******************************************************************************
*
*	FUNCTION:	ExtractToMem(FILE,DWORD) - extract file from archive
*
******************************************************************************/
/* Zlib inflate of a single MPQ compressed block. Returns the number
 * of bytes decompressed, or 0 on failure. The caller has already
 * stripped the 1-byte method indicator. */
static UInt32 ExtZlibInflate(const UInt8 *src, UInt32 src_len,
                             UInt8 *dst, UInt32 dst_cap)
{
   z_stream zs;
   int ret;
   memset(&zs, 0, sizeof(zs));
   zs.next_in   = (Bytef *) src;
   zs.avail_in  = src_len;
   zs.next_out  = dst;
   zs.avail_out = dst_cap;
   if (inflateInit(&zs) != Z_OK) return 0;
   ret = inflate(&zs, Z_FINISH);
   inflateEnd(&zs);
   if (ret != Z_STREAM_END && ret != Z_OK) return 0;
   return (UInt32) zs.total_out;
}

/* Extract block-table entry `entry` into `mp_new`, which must hold the
 * entry's unpacked size (block_table[entry * 4 + 2] bytes). Every sector is
 * checked against the archive, the 4 KB sector buffers and the output before
 * it is read or copied. Returns 0, or -1 for an entry the archive cannot back
 * (the output is then incomplete). */
int ExtractToMem(void * mp_new, DWORD entry)
{
	DWORD  size_pack,size_unpack;
	UInt8  * read_buffer,*write_buffer;
	UInt32 i,j,offset_body,flag,crc_file=0;
	UInt32 num_block,lenght_read,iteration;
    char *szNameFile;
    UInt8 metod;
    params param;
    UBYTE *buff_ptr = mp_new;
    UBYTE *buff_end;
    uint64_t body;

    if (entry >= glb_mpq->count_files)
       return -1;
    offset_body = *(glb_mpq->block_table + entry * 4);     // get offset of file in mpq
    size_unpack = *(glb_mpq->block_table + entry * 4 + 2); // get unpacked size of file
    flag = *(glb_mpq->block_table + entry * 4 + 3);        // get flags for file
    buff_end = buff_ptr + size_unpack;
    body = (uint64_t)glb_mpq->offset_mpq + offset_body;
    if (body > glb_mpq->archive_len)
       return -1;

    if (flag & 0x30000)
    { // If file is coded, calculate its crc
       if (*(glb_mpq->identify_table + entry) & 0x1)
       { // . Calculate crc_file for identified file:
          szNameFile = glb_mpq->filename_table + MPQTYPES_MAX_PATH * entry; // . . get name of file
          if (strrchr(szNameFile, '\\'))
             szNameFile = strrchr(szNameFile, '\\') + 1;
          crc_file = Crc(szNameFile, glb_mpq->massive_base,
                         0x300); // . . calculate crc_file (for Diablo I MPQs)

          /* edit by Sloan Roy 17 Nov 2002 : must be
               if ((flag & 0x20200) == 0x20200)
            instead of
               if (flag & 0x20200) */

          if ((flag & 0x20200) == 0x20200) // . . if flag indicates Starcraft MPQ

             crc_file = (crc_file + offset_body) ^
                        size_unpack; // . . calculate crc_file (for Starcraft MPQs)
       }
       else
          crc_file = GetUnknowCrc(entry); // . calculate crc_file for not identified file:
    }

    if (flag & 0x200 || flag & 0x100)
    { // IF FILE IS PACKED:
       DWORD data_block_count;
       if (size_unpack == 0)
          return 0; // . nothing to unpack (and no sector table)
       data_block_count = (size_unpack - 1) / 0x1000 + 1; // . actual data sector count
       num_block = data_block_count + 1;                  // . header_entries: data + end-sentinel
       if (flag & 0x04000000)
          num_block++; // . + 1 for MPQ_FILE_SECTOR_CRC tail
       if (num_block > MPQ_FILE_HEADER_MAX)
          return -1; // . more sectors than file_header holds
       if (!mpq_read_dwords_at(glb_mpq->file_header, body, num_block)) // . read file header
          return -1;
       if (flag & 0x30000)
          Decode(glb_mpq->file_header, glb_mpq->massive_base, (crc_file - 1),
                 num_block); // . decode file header (if file is coded)
       read_buffer = glb_mpq->read_buffer_start;
       for (j = 0; j < data_block_count; j++)
       {
          int handled = 0;
          if (*(glb_mpq->file_header + j + 1) < *(glb_mpq->file_header + j))
             return -1; // . a sector that ends before it starts
          lenght_read = *(glb_mpq->file_header + j + 1) -
                        *(glb_mpq->file_header + j); // . get lenght of block to read
          if (lenght_read > MPQ_SECTOR_SIZE)
             return -1; // . a sector never packs larger than itself
          if (fread(read_buffer, sizeof(char), lenght_read, glb_mpq->fpMpq) !=
              lenght_read) // . read block
             return -1;
          if (flag & 0x30000)
             Decode((DWORD *)read_buffer, glb_mpq->massive_base, crc_file,
                    lenght_read / 4); // . decode block (if file is coded)
          if (
             lenght_read == 0x1000 ||
             (j == data_block_count - 1 &&
              lenght_read ==
                 (size_unpack &
                  0xFFF))) // . if block is unpacked (its lenght=0x1000 or its last block and lenght=remainder)
          {
             if (lenght_read > (size_t)(buff_end - buff_ptr))
                return -1;
             memcpy(buff_ptr, read_buffer, lenght_read);
             buff_ptr += lenght_read;
          }
          else
          { // . block is packed
             if (flag & 0x200)
             { // . If this file is from Starcraft MPQ (or Diablo 2), then
                if (lenght_read == 0)
                   return -1;         // . . no room for the method byte
                metod = *read_buffer; // . . first byte determinates metod of packing
                iteration = 0;
                for (i = 0; i < 4; i++)
                { // . . calculate number of iterations
                   if (metod & glb_mpq->avail_metods[i])
                      iteration++;
                }
                read_buffer += 1;
                lenght_read -= 1;
             }
             else
             { // . Else: file is from Diablo I MPQ, then
                iteration = 1;
                metod = 8; // . .file is compressed with DCL
             }
             write_buffer = glb_mpq->write_buffer_start;
             if (metod & 0x02)
             {
                /* Zlib (deflate). D2 uses this for the (listfile) and
					 * a handful of other files. Without this branch the
					 * surrounding code falls through every if and
					 * memcpys an uninitialised write_buffer to the
					 * output, leaving the destination filled with 0xCD
					 * in MSVC Debug builds.
					 *
					 * NB: we deliberately don't run the
					 * iteration--/buffer-swap dance the other methods
					 * use. 0x02 isn't registered in avail_metods so
					 * iteration is 0 here; underflowing it would alias
					 * read_buffer to write_buffer next iteration and
					 * the subsequent fread would clobber the inflate
					 * output we just produced. In real D2 0x02 is
					 * always solo, so chained methods don't apply. */
                handled = 1;
                lenght_read = ExtZlibInflate(read_buffer, lenght_read, write_buffer, 0x1000);
                if (lenght_read == 0)
                {
                   /* Zlib failed for this block; skip the expected
						 * unpacked size (zero-filled) so subsequent blocks
						 * land at the right offset. */
                   UInt32 expected = (j == data_block_count - 1) ? (size_unpack & 0xFFF) : 0x1000;
                   if (expected > (size_t)(buff_end - buff_ptr))
                      return -1;
                   memset(buff_ptr, 0, expected);
                   buff_ptr += expected;
                   read_buffer = glb_mpq->read_buffer_start;
                   crc_file++;
                   continue;
                }
             }
             if (metod & 0x08)
             {
                handled = 1;
                param.buf_in = read_buffer;
                param.in_end = read_buffer + lenght_read;
                param.buf_out = write_buffer;
                param.out_end = write_buffer + MPQ_SECTOR_SIZE;
                param.overflow = 0;
                glb_mpq->lenght_write = 0;
                explode(&read_data, &write_data, &param);
                if (param.overflow)
                   return -1; // . . unpacks to more than a sector
                lenght_read = glb_mpq->lenght_write;
                iteration--;
                if (iteration)
                {
                   read_buffer = write_buffer;
                   write_buffer = glb_mpq->read_buffer_start;
                }
             }
             if (metod & 0x01)
             {
                handled = 1;
                if (!MPQ_WAV_UNP_USABLE)
                {
                   mpq_wav_unsupported("ExtWavUnp1");
                   return -1;
                }
                lenght_read = ExtWavUnp1((UInt32)(uintptr_t)read_buffer, (UInt32)lenght_read,
                                         (UInt32)(uintptr_t)write_buffer, 0x1000);
                iteration--;
                if (iteration)
                {
                   read_buffer = write_buffer;
                   write_buffer = glb_mpq->read_buffer_start;
                }
             }
             if (metod & 0x40)
             {
                handled = 1;
                if (!MPQ_WAV_UNP_USABLE)
                {
                   mpq_wav_unsupported("ExtWavUnp2");
                   return -1;
                }
                lenght_read = ExtWavUnp2((UInt32)(uintptr_t)read_buffer, (UInt32)lenght_read,
                                         (UInt32)(uintptr_t)write_buffer, 0x1000);
             }
             if (metod & 0x80)
             {
                handled = 1;
                if (!MPQ_WAV_UNP_USABLE)
                {
                   mpq_wav_unsupported("ExtWavUnp3");
                   return -1;
                }
                lenght_read = ExtWavUnp3((UInt32)(uintptr_t)read_buffer, (UInt32)lenght_read,
                                         (UInt32)(uintptr_t)write_buffer, 0x1000);
             }
             /* No method we can undo: the old code copied whatever the
				 * write buffer held from the previous sector. */
             if (!handled)
                return -1;
             if (lenght_read > MPQ_SECTOR_SIZE || lenght_read > (size_t)(buff_end - buff_ptr))
                return -1;
             memcpy(buff_ptr, write_buffer, lenght_read);
             buff_ptr += lenght_read;

             read_buffer = glb_mpq->read_buffer_start;
          }
          crc_file++; // . calculate crc_file for next block
       }
       if (buff_ptr < buff_end)
          memset(buff_ptr, 0, (size_t)(buff_end - buff_ptr)); // . sectors came up short
    }

    else
    { // IF FILE IS NOT PACKED
       DWORD rem;
       size_pack = *(glb_mpq->block_table + entry * 4 + 1); // get size  of file
       /* stored as is: it must fit both the archive and the output */
       if (size_pack > size_unpack || size_pack > glb_mpq->archive_len - body)
          return -1;
       if (flag & 0x30000)
          lenght_read = 0x1000; // if file is coded, lenght_read=0x1000 (4 KB)
       else
          lenght_read = 0x60000; // if file is not coded, lenght_read=0x60000 (384KB)
       if (size_pack < lenght_read)
          lenght_read = size_pack; // if size of file < lenght_read, lenght read = size of file
       read_buffer = glb_mpq->read_buffer_start;
       if (lenght_read)
       {
          num_block = size_pack / lenght_read;
          rem = size_pack % lenght_read;
       }
       else
       {
          num_block = 0;
          rem = 0;
       }
       if (fseek(glb_mpq->fpMpq, (long)body, SEEK_SET) != 0)
          return -1;
       for (j = 0; j < num_block; j++)
       {
          if (fread(read_buffer, 1, lenght_read, glb_mpq->fpMpq) != lenght_read)
             return -1;
          if (flag & 0x30000)
          {
             Decode((DWORD *)read_buffer, glb_mpq->massive_base, crc_file,
                    lenght_read / 4); // if file is coded, decode block
             crc_file++;              // and calculate crc_file for next block
          }
          memcpy(buff_ptr, read_buffer, lenght_read);
          buff_ptr += lenght_read;
       }
       if (rem)
       {
          if (fread(read_buffer, 1, rem, glb_mpq->fpMpq) != rem)
             return -1;
          if (flag & 0x30000)
             Decode((DWORD *)read_buffer, glb_mpq->massive_base, crc_file, rem / 4);
          memcpy(buff_ptr, read_buffer, rem);
          buff_ptr += rem;
       }
       if (buff_ptr < buff_end)
          memset(buff_ptr, 0, (size_t)(buff_end - buff_ptr));
    }
    return 0;
}

#ifdef WIN32
   #pragma warning (pop)
#endif
