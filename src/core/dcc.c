/* Derived from win_ds1edit by Paul Siramy (originally dccinfo.c).
 * See NOTICE at the repository root for attribution and license status. */

#include <stdio.h>
#include <limits.h>
#include <string.h>
#include "types.h"

#include "core/dcc.h"

/* Definitions for the extern declarations in dcc.h. */
char dcc_error[512];
int  dcc_bits_width_table[16];
#define DCC_INDEX_PIXEL_LIMIT (UINT64_C(64)*1024*1024)

/* #define DCCINFO_SAVE_PNG */ /* Debug: saves each DCC frame as dXX-fXXX.png */


// ==========================================================================
// just a simple (but necessary) initialization
void dcc_init(void)
{
   int i,
       temp[16] = {0, 1, 2, 4, 6, 8, 10, 12, 14, 16, 20, 24, 26, 28, 30, 32};

   for (i=0; i<16; i++)
      dcc_bits_width_table[i] = temp[i];

   memset(dcc_error, 0, sizeof(dcc_error));
}


// ==========================================================================
// copy 'bytes_number' bytes into 'dest' from the current byte position
//    in the bitstream
// return 0 on success, non-zero if error
int dcc_read_bytes(DCC_BITSTREAM_S *bs, int bytes_number, void *dest)
{
   int i;
   if (!bs || bytes_number < 0 || (bytes_number && (!dest || !bs->data)))
   { snprintf(dcc_error, sizeof dcc_error, "dcc_read_bytes(): invalid request\n"); return 1; }
   if (bs->cur_bit || bs->cur_bit_num > bs->size ||
       (UDWORD)bytes_number > (bs->size-bs->cur_bit_num)/8)
   { snprintf(dcc_error, sizeof dcc_error, "dcc_read_bytes(): unaligned or truncated byte stream\n"); return 1; }
   for (i = 0; i < bytes_number; ++i)
   {
      ((UBYTE *)dest)[i] = bs->data[bs->cur_byte++];
      bs->cur_bit_num += 8;
   }
   return 0;
}

// ========================================================================== 
// Read up to one 32-bit word, LSB first. Signed values remain 32-bit bit
// patterns; callers widening into host long must explicitly sign-extend them.
int dcc_read_bits(DCC_BITSTREAM_S *bs, int bits_number, int is_signed, UDWORD *dest)
{
   int bit;
   if (!dest) { snprintf(dcc_error, sizeof dcc_error, "dcc_read_bits(): missing output\n"); return 1; }
   *dest = 0;
   if (!bs || bits_number < 0 || bits_number > 32 || bs->cur_bit > 7 ||
       bs->cur_bit_num > bs->size || (UDWORD)bits_number > bs->size-bs->cur_bit_num ||
       (bits_number && !bs->data))
   { snprintf(dcc_error, sizeof dcc_error, "dcc_read_bits(): invalid or truncated bit stream\n"); return 1; }
   if (!bits_number) return 0;
   for (bit = 0; bit < bits_number; ++bit)
   {
      if (bs->data[bs->cur_byte] & (1u << bs->cur_bit)) *dest |= UINT32_C(1) << bit;
      ++bs->cur_bit_num;
      if (++bs->cur_bit == 8) { bs->cur_bit = 0; ++bs->cur_byte; }
   }
   if (is_signed && bits_number < 32 && (*dest & (UINT32_C(1) << (bits_number-1))))
      *dest |= UINT32_MAX << bits_number;
   return 0;
}


// ==========================================================================
// read 1 frame header, from a direction bitstream
// return 0 on success, non-zero if error
int dcc_frame_header_bitstream(DCC_S *dcc, DCC_BITSTREAM_S *bs, int d, int f)
{
   DCC_DIRECTION_S * dir = & dcc->direction[d];
   DCC_FRAME_S     * frm = & dcc->frame[d][f];
   int             sign, width=0, i;
   UDWORD          value;
   void            * ptr = NULL;
   char            add_error[80], str[30];

   
   // read frame datas
   for (i=0; i<8; i++)
   {
      sign = FALSE;
      switch(i)
      {
         case 0 :
            width = dir->variable0_bits;
            ptr   = & frm->variable0;
            strcpy(str, "variable0");
            break;
            
         case 1 :
            width = dir->width_bits;
            ptr   = & frm->width;
            strcpy(str, "width");
            break;
            
         case 2 :
            width = dir->height_bits;
            ptr   = & frm->height;
            strcpy(str, "height");
            break;
            
         case 3 :
            sign  = TRUE;
            width = dir->xoffset_bits;
            ptr   = & frm->xoffset;
            strcpy(str, "xoffset");
            break;
            
         case 4 :
            sign  = TRUE;
            width = dir->yoffset_bits;
            ptr   = & frm->yoffset;
            strcpy(str, "yoffset");
            break;
            
         case 5 :
            width = dir->optional_bytes_bits;
            ptr   = & frm->optional_bytes;
            strcpy(str, "optional_bytes");
            break;
            
         case 6 :
            width = dir->coded_bytes_bits;
            ptr   = & frm->coded_bytes;
            strcpy(str, "coded_bytes");
            break;
            
         case 7 :
            width = 1;
            ptr   = & frm->bottom_up;
            strcpy(str, "bottom_up");
            break;
      }
      if (dcc_read_bits(bs, dcc_bits_width_table[width], sign, &value))
      {
         sprintf(add_error, "frame header %i, %s\n", f, str);
         strcat(dcc_error, add_error);
         return 1;
      }
      if (i == 3) frm->xoffset = (int32_t)value;
      else if (i == 4) frm->yoffset = (int32_t)value;
      else *(UDWORD *)ptr = value;
   }
      
   // Validate geometry before arithmetic and before allocating any cells.
   {
      int64_t xmin = frm->xoffset, xmax = xmin+(int64_t)frm->width-1;
      int64_t ymin, ymax;
      if (frm->bottom_up) { ymin = frm->yoffset; ymax = ymin+(int64_t)frm->height-1; }
      else { ymax = frm->yoffset; ymin = ymax-(int64_t)frm->height+1; }
      if (!frm->width || !frm->height || (uint64_t)frm->width*frm->height > DCC_INDEX_PIXEL_LIMIT ||
          xmin < LONG_MIN || xmax > LONG_MAX || ymin < LONG_MIN || ymax > LONG_MAX)
      { snprintf(dcc_error,sizeof dcc_error,"dcc_frame_header_bitstream(): invalid geometry/decode budget\n"); return 1; }
      frm->box.xmin = (long)xmin; frm->box.xmax = (long)xmax;
      frm->box.ymin = (long)ymin; frm->box.ymax = (long)ymax;
      frm->box.width = frm->width; frm->box.height = frm->height;
   }

   // end
   return 0;
}


// ==========================================================================
// init the bitstreams for this direction
void dcc_init_dir_bitstream(DCC_S * dcc, DCC_BITSTREAM_S * bs, int d)
{
   DCC_BITSTREAM_S * ec, * pm, * et, * rp, * pcd;
   UDWORD          glb_bit = (bs->cur_byte * 8) + bs->cur_bit;


   // init temporary bitstream pointers
   ec  = & dcc->direction[d].equal_cell_bitstream;
   pm  = & dcc->direction[d].pixel_mask_bitstream;
   et  = & dcc->direction[d].encoding_type_bitstream;
   rp  = & dcc->direction[d].raw_pixel_bitstream;
   pcd = & dcc->direction[d].pixel_code_and_displacment_bitstream;
   
   // equal cell bitstream
   if (dcc->direction[d].compression_flag & 0x02)
   {
      ec->data        = bs->data + (glb_bit / 8);
      ec->cur_bit     = (UBYTE) (glb_bit % 8);
      ec->cur_bit_num = 0;
      ec->cur_byte    = 0;
      ec->size        = dcc->direction[d].equal_cell_bitstream_size;
      glb_bit        += ec->size;
   }

   // pixel mask bitstream
   pm->data        = bs->data + (glb_bit / 8);
   pm->cur_bit     = (UBYTE) (glb_bit % 8);
   pm->cur_bit_num = 0;
   pm->cur_byte    = 0;
   pm->size        = dcc->direction[d].pixel_mask_bitstream_size;
   glb_bit        += pm->size;
   
   if (dcc->direction[d].compression_flag & 0x01)
   {
      // encoding type bitstream
      et->data        = bs->data + (glb_bit / 8);
      et->cur_bit     = (UBYTE) (glb_bit % 8);
      et->cur_bit_num = 0;
      et->cur_byte    = 0;
      et->size        = dcc->direction[d].encoding_type_bitstream_size;
      glb_bit        += et->size;

      // raw pixel bitstream
      rp->data        = bs->data + (glb_bit / 8);
      rp->cur_bit     = (UBYTE) (glb_bit % 8);
      rp->cur_bit_num = 0;
      rp->cur_byte    = 0;
      rp->size        = dcc->direction[d].raw_pixel_bitstream_size;
      glb_bit        += rp->size;
   }

   // pixel code and displacment bitstream
   pcd->data        = bs->data + (glb_bit / 8);
   pcd->cur_bit     = (UBYTE) (glb_bit % 8);
   pcd->cur_bit_num = 0;
   pcd->cur_byte    = 0;
   pcd->size        = bs->size - glb_bit;

// debug
/*
printf("current bitstream\n");
printf("   data        = %p\n",  bs->data);
printf("   size        = %lu\n", bs->size);
printf("   cur_byte    = %lu\n", bs->cur_byte);
printf("   cur_bit     = %i\n",  bs->cur_bit);
printf("   cur_bit_num = %lu\n", bs->cur_bit_num);

printf("equal cell bitstream\n");
printf("   data        = %p\n",  ec->data);
printf("   size        = %lu\n", ec->size);
printf("   cur_byte    = %lu\n", ec->cur_byte);
printf("   cur_bit     = %i\n",  ec->cur_bit);
printf("   cur_bit_num = %lu\n", ec->cur_bit_num);

printf("pixel mask bitstream\n");
printf("   data        = %p\n",  pm->data);
printf("   size        = %lu\n", pm->size);
printf("   cur_byte    = %lu\n", pm->cur_byte);
printf("   cur_bit     = %i\n",  pm->cur_bit);
printf("   cur_bit_num = %lu\n", pm->cur_bit_num);

printf("encoding type cell bitstream\n");
printf("   data        = %p\n",  et->data);
printf("   size        = %lu\n", et->size);
printf("   cur_byte    = %lu\n", et->cur_byte);
printf("   cur_bit     = %i\n",  et->cur_bit);
printf("   cur_bit_num = %lu\n", et->cur_bit_num);

printf("raw_pixel bitstream\n");
printf("   data        = %p\n",  rp->data);
printf("   size        = %lu\n", rp->size);
printf("   cur_byte    = %lu\n", rp->cur_byte);
printf("   cur_bit     = %i\n",  rp->cur_bit);
printf("   cur_bit_num = %lu\n", rp->cur_bit_num);

printf("pixel code & displacment cell bitstream\n");
printf("   data        = %p\n",  pcd->data);
printf("   size        = %lu\n", pcd->size);
printf("   cur_byte    = %lu\n", pcd->cur_byte);
printf("   cur_bit     = %i\n",  pcd->cur_bit);
printf("   cur_bit_num = %lu\n", pcd->cur_bit_num);
*/
}


// ==========================================================================
// read the optional datas (if any) from 1 direction bitstream
// return 0 on success, non-zero if error
int dcc_optional_datas(DCC_S * dcc, DCC_BITSTREAM_S * bs, int d)
{
   UDWORD size = 0;
   int    f;
   char   add_error[80];

   
   // check if any optional datas
   for (f=0; f < dcc->header.frames_per_dir; f++)
      size += dcc->frame[d][f].optional_bytes;
   if (size == 0)
      return 0; // nothing to read
      
   // byte boundary
   if (bs->cur_bit)
   {
      // skip alignment bits
      bs->cur_bit_num += 8 - bs->cur_bit;
      bs->cur_bit = 0;
      bs->cur_byte ++;
   }

   // read the datas
   for (f=0; f < dcc->header.frames_per_dir; f++)
   {
      size = dcc->frame[d][f].optional_bytes;
      if (size)
      {
         // malloc
         dcc->frame[d][f].optional_bytes_data = (UBYTE *) malloc (size);
         if (dcc->frame[d][f].optional_bytes_data == NULL)
         {
            sprintf(dcc_error,
               "dcc_optional_datas() : can't allocate "
               "%li bytes for optional_byte_data\n"
               "direction %i, frame %i\n",
               (long)size, d, f);
            return 1;
         }

         // get them
         if (dcc_read_bytes(bs, size, dcc->frame[d][f].optional_bytes_data))
         {
            sprintf(add_error, "direction %i, frame %i\n", d, f);
            strcat(dcc_error, add_error);
            return 1;
         }
      }
   }

   // end
   return 0;
}


// ==========================================================================
// read the size of the other bitstreams from 1 direction bitstream
// return 0 on success, non-zero if error
int dcc_other_bitstream_size(DCC_S * dcc, DCC_BITSTREAM_S * bs, int d)
{
   char add_error[80];

   
   // equal cell bitstream
   if (dcc->direction[d].compression_flag & 0x02)
   {
      if (dcc_read_bits(bs, 20, FALSE,
             & dcc->direction[d].equal_cell_bitstream_size))
      {
         sprintf(add_error,
                 "direction %i, equal_cell_bitstream_size\n", d);
         strcat(dcc_error, add_error);
         return 1;
      }
   }
   
   // pixel mask bitstream
   if (dcc_read_bits(bs, 20, FALSE,
          & dcc->direction[d].pixel_mask_bitstream_size))
   {
      sprintf(add_error,
              "direction %i, pixel_mask_bitstream_size\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   
   if (dcc->direction[d].compression_flag & 0x01)
   {
      // encoding type bitstream
      if (dcc_read_bits(bs, 20, FALSE,
             & dcc->direction[d].encoding_type_bitstream_size))
      {
         sprintf(add_error,
                 "direction %i, encoding_type_bitstream_size\n", d);
         strcat(dcc_error, add_error);
         return 1;
      }

      // raw pixel bitstream
      if (dcc_read_bits(bs, 20, FALSE,
             & dcc->direction[d].raw_pixel_bitstream_size))
      {
         sprintf(add_error,
                 "direction %i, raw_pixel_bitstream_size\n", d);
         strcat(dcc_error, add_error);
         return 1;
      }
   }

   // end
   return 0;
}


// ==========================================================================
// read the 256 bits of the pixel values key from 1 direction bitstream
// TODO : may need big optimization... but that's not a process that is
//   use heavilly in a dcc decoding, so I can also left it in this state
// return 0 on success, non-zero if error
int dcc_pixel_values_key(DCC_S * dcc, DCC_BITSTREAM_S * bs, int d)
{
   char   add_error[80];
   int    i, idx = 0;
   UDWORD tmp;

   for (i=0; i<256; i++)
   {
      if (dcc_read_bits(bs, 1, FALSE, & tmp))
      {
         sprintf(add_error,
                 "direction %i, pixel_values %i\n", d, i);
         strcat(dcc_error, add_error);
         return 1;
      }
      if (tmp)
         dcc->direction[d].pixel_values[idx++] = (UBYTE) i;
   }

   // end
   return 0;
}


// ==========================================================================
// make the cells for the frame buffer, to prepare the stage 1 & 2
// return 0 on success, non-zero if error
int dcc_prepare_buffer_cells(DCC_S * dcc, int d)
{
   DCC_DIRECTION_S * dir = & dcc->direction[d];
   DCC_CELL_S      * cell;
   int             buffer_w, buffer_h, tmp, nb_cell_w, nb_cell_h, nb_cell,
                   size, * cell_w, * cell_h, i, x0, y0, x, y;

   buffer_w = dir->box.width;
   buffer_h = dir->box.height;


   tmp = buffer_w - 1;
   nb_cell_w = 1 + (tmp / 4);
      
   tmp = buffer_h - 1;
   nb_cell_h = 1 + (tmp / 4);

   nb_cell = nb_cell_w * nb_cell_h;
   size = nb_cell * sizeof(DCC_CELL_S);
   dir->buffer_ptr = (DCC_CELL_S *) malloc(size);
   if (dir->buffer_ptr == NULL)
   {
      sprintf(dcc_error, "dcc_prepare_buffer_cells() :\n"
                         "can't allocate %i bytes for dir->buffer_ptr\n",
                         size);
      return 1;
   }
   memset(dir->buffer_ptr, 0, size);

   size   = nb_cell_w * sizeof(int);
   cell_w = (int *) malloc(size);
   if (cell_w == NULL)
   {
      sprintf(dcc_error, "dcc_prepare_buffer_cells() :\n"
                         "can't allocate %i bytes for cell_w\n",
                         size);
      return 1;
   }

   size   = nb_cell_h * sizeof(int);
   cell_h = (int *) malloc(size);
   if (cell_h == NULL)
   {
      free(cell_w);
      sprintf(dcc_error, "dcc_prepare_buffer_cells() :\n"
                         "can't allocate %i bytes for cell_h\n",
                         size);
      return 1;
   }

   if (nb_cell_w == 1)
      cell_w[0] = buffer_w;
   else
   {
      for (i=0; i < (nb_cell_w - 1); i++)
         cell_w[i] = 4;
      cell_w[nb_cell_w - 1] = buffer_w - (4 * (nb_cell_w - 1));
   }

   if (nb_cell_h == 1)
      cell_h[0] = buffer_h;
   else
   {
      for (i=0; i < (nb_cell_h - 1); i++)
         cell_h[i] = 4;
      cell_h[nb_cell_h - 1] = buffer_h - (4 * (nb_cell_h - 1));
   }

   dir->nb_cells_w = nb_cell_w;
   dir->nb_cells_h = nb_cell_h;

   y0 = 0;
   for (y=0; y < nb_cell_h; y++)
   {
      x0 = 0;
      for (x=0; x < nb_cell_w; x++)
      {
         cell      = & dir->buffer_ptr[x + (y * nb_cell_w)];
         cell->w   = cell_w[x];
         cell->h   = cell_h[y];
         cell->bmp = al_create_sub_bitmap(dir->bmp, x0, y0, cell->w, cell->h);
         if (cell->bmp == NULL)
         {
            sprintf(dcc_error, "dcc_prepare_buffer_cells() :\n"
                               "can't create sub_bitmap for cell->bmp x0=%i, y0=%i\n",
                               x0, y0);
            return 1;
         }
         x0 += 4;
      }
      y0 += 4;
   }

   free(cell_w);
   free(cell_h);

   return 0;
}


// ==========================================================================
// make the cells of 1 frame, called during stage 1, but used mainly
// for stage 2
// return 0 on success, non-zero if error
int dcc_prepare_frame_cells(DCC_S * dcc, int d, int f)
{
   DCC_DIRECTION_S * dir   = & dcc->direction[d];
   DCC_FRAME_S     * frame = & dcc->frame[d][f];
   DCC_CELL_S      * cell = NULL;
   int             frame_w, frame_h, w, h, tmp,
                   nb_cell_w, nb_cell_h, nb_cell,
                   size, * cell_w, * cell_h, i, x0, y0, x, y;

   frame_w = frame->box.width;
   frame_h = frame->box.height;

   // width (in # of pixels) in 1st column
   w = 4 - ((frame->box.xmin - dir->box.xmin) % 4);
   
   if ((frame_w - w) <= 1) // if 2nd column is 0 or 1 pixel width
      nb_cell_w = 1;
   else
   {
      // so, we have minimum 2 pixels behind 1st column
      tmp = frame_w - w - 1; // tmp is minimum 1, can't be 0
      nb_cell_w = 2 + (tmp / 4);
      if ((tmp % 4) == 0)
         nb_cell_w--;
   }

   h = 4 - ((frame->box.ymin - dir->box.ymin) % 4);
   if ((frame_h - h) <= 1)
      nb_cell_h = 1;
   else
   {
      tmp = frame_h - h - 1;
      nb_cell_h = 2 + (tmp / 4);
      if ((tmp % 4) == 0)
         nb_cell_h--;
   }

   nb_cell = nb_cell_w * nb_cell_h;
   size = nb_cell * sizeof(DCC_CELL_S);
   frame->cell = (DCC_CELL_S *) malloc(size);
   if (frame->cell == NULL)
   {
      sprintf(dcc_error, "dcc_prepare_frame_cells() :\n"
                         "can't allocate %i bytes for frame->cell\n",
                         size);
      return 1;
   }
   memset(frame->cell, 0, size);

   size   = nb_cell_w * sizeof(int);
   cell_w = (int *) malloc(size);
   if (cell_w == NULL)
   {
      sprintf(dcc_error, "dcc_prepare_frame_cells() :\n"
                         "can't allocate %i bytes for cell_w\n",
                         size);
      return 1;
   }

   size   = nb_cell_h * sizeof(int);
   cell_h = (int *) malloc(size);
   if (cell_h == NULL)
   {
      free(cell_w);
      sprintf(dcc_error, "dcc_prepare_frame_cells() :\n"
                         "can't allocate %i bytes for cell_h\n",
                         size);
      return 1;
   }

   if (nb_cell_w == 1)
      cell_w[0] = frame_w;
   else
   {
      cell_w[0] = w;
      for (i=1; i < (nb_cell_w - 1); i++)
         cell_w[i] = 4;
      cell_w[nb_cell_w - 1] = frame_w - w - (4 * (nb_cell_w - 2));
   }

   if (nb_cell_h == 1)
      cell_h[0] = frame_h;
   else
   {
      cell_h[0] = h;
      for (i=1; i < (nb_cell_h - 1); i++)
         cell_h[i] = 4;
      cell_h[nb_cell_h - 1] = frame_h - h - (4 * (nb_cell_h - 2));
   }

   frame->nb_cells_w = nb_cell_w;
   frame->nb_cells_h = nb_cell_h;

   y0 = frame->box.ymin - dir->box.ymin;
   for (y=0; y < nb_cell_h; y++)
   {
      x0 = frame->box.xmin - dir->box.xmin;
      for (x=0; x < nb_cell_w; x++)
      {
         cell = & frame->cell[x + (y * nb_cell_w)];
         cell->x0  = x0;
         cell->y0  = y0;
         cell->w   = cell_w[x];
         cell->h   = cell_h[y];
         cell->bmp = al_create_sub_bitmap(dir->bmp, x0, y0, cell->w, cell->h);
         x0 += cell->w;
      }
      y0 += cell->h;
   }

   free(cell_w);
   free(cell_h);

   return 0;
}


// ==========================================================================
// stage 1 of the decompression of the direction frames
// return 0 on success, non-zero if error
int dcc_fill_pixel_buffer(DCC_S * dcc, int d)
{
   DCC_DIRECTION_S * dir = & dcc->direction[d];
   DCC_FRAME_S     * frame;
   DCC_PB_ENTRY_S  * old_entry, * new_entry;
   long            cell0_x, cell0_y, cell_w, cell_h;
   UDWORD          tmp, pixel_mask=0, encoding_type, last_pixel, read_pixel[4],
                   pix_displ;
   int             nb_cell, size;
   int             i, f, curr_cell_x, curr_cell_y, curr_cell;
   int             nb_pix_table[16] =
                      {0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4};
   int             x, y, nb_pix, next_cell, curr_idx,
                   pb_idx = -1; // current entry of pixel_buffer
   DCC_PB_ENTRY_S  ** cell_buffer;
   int             buff_w, buff_h, decoded_pix;
   char            add_error[256];


   // create & init pixel buffer
   size = DCC_MAX_PB_ENTRY * sizeof(DCC_PB_ENTRY_S);
   dir->pixel_buffer = (DCC_PB_ENTRY_S *) malloc(size);
   if (dir->pixel_buffer == NULL)
   {
      sprintf(dcc_error, "dcc_fill_pixel_buffer() : can't allocate "
                         "%i bytes for pixel_buffer (max entry = %i)\n",
                         size, DCC_MAX_PB_ENTRY);
      return 1;
   }
   memset(dir->pixel_buffer, 0, size);
   for (i=0; i < DCC_MAX_PB_ENTRY; i++)
   {
      dir->pixel_buffer[i].frame            = -1;
      dir->pixel_buffer[i].frame_cell_index = -1;
   }

   // frame buffer, will be simply called as "buffer" for now
   dir->bmp = al_create_bitmap(dir->box.width, dir->box.height);
   if (dir->bmp == NULL)
   {
      sprintf(dcc_error, "dcc_fill_pixel_buffer() : can't create buffer bitmap "
                         "of %i * %i pixels\n",
                         (int)dir->box.width, (int)dir->box.height);
      return 1;
   }
   a5_clear(dir->bmp); // all 0

   // create sub-bitmaps into this dir->bmp, 1 for each cells
   if (dcc_prepare_buffer_cells(dcc, d))
      return 1;

   // create & init cell_buffer (for stage 1 only)
   // this buffer is a table of pointer to the current pixelbuffer entry
   // of 1 buffer cell
   buff_w  = dir->nb_cells_w;
   buff_h  = dir->nb_cells_h;
   nb_cell = buff_w * buff_h;
   size    = nb_cell * sizeof(DCC_PB_ENTRY_S *);
   cell_buffer = (DCC_PB_ENTRY_S **) malloc(size);
   if (cell_buffer == NULL)
   {
      sprintf(dcc_error, "dcc_fill_pixel_buffer() : can't allocate "
                         "%i bytes for cell_buffer (%i cells)\n",
                         size, nb_cell);
      return 1;
   }
   memset(cell_buffer, 0, size);

   // for all frames of this direction
   for (f=0; f < dcc->header.frames_per_dir; f++)
   {
      // make cells of this frame
      if (dcc_prepare_frame_cells(dcc, d, f))
      {
         free(cell_buffer);
         return 1;
      }

      frame   = & dcc->frame[d][f];
      cell_w  = frame->nb_cells_w;
      cell_h  = frame->nb_cells_h;
      cell0_x = (frame->box.xmin - dir->box.xmin) / 4;
      cell0_y = (frame->box.ymin - dir->box.ymin) / 4;
      
      // for each cells of this frame
      for (y=0; y < cell_h; y++)
      {
         curr_cell_y = cell0_y + y;
         for (x=0; x < cell_w; x++)
         {
            curr_cell_x = cell0_x + x;
            curr_cell   = curr_cell_x + (curr_cell_y * buff_w);
            if (curr_cell >= nb_cell)
            {
               sprintf(dcc_error, "dcc_fill_pixel_buffer() : "
                  "can't check the cell %i in cell_buffer,\n"
                  "run-time max cell is %i\n"
                  "dir %i, frm %i, x=%i, y=%i\n",
                  curr_cell, nb_cell,
                  d, f, x, y);
               free(cell_buffer);
               return 1;
            }

            // check if this cell need a new entry in pixel_buffer
            next_cell = FALSE;
            if (cell_buffer[curr_cell] != NULL)
            {
               if (dir->equal_cell_bitstream_size)
               {
                  if (dcc_read_bits( & dir->equal_cell_bitstream,
                                     1, FALSE, & tmp))
                  {
                     sprintf(add_error, "dcc_fill_pixel_buffer() : "
                        "equal_cell bitstream\ndirection %i, frame %i, "
                        "curr_cell %i\n",
                         d, f, curr_cell);
                     strcat(dcc_error, add_error);
                     free(cell_buffer);
                     return 1;
                  }
               }
               else
                  tmp = 0;
               if (tmp == 0)
               {
                  if (dcc_read_bits( & dir->pixel_mask_bitstream,
                                     4, FALSE, & pixel_mask))
                  {
                     sprintf(add_error, "dcc_fill_pixel_buffer() : "
                        "pixel_mask bitstream\n"
                        "direction %i, frame %i, curr_cell %i\n"
                        "x=%i, y=%i\n",
                         d, f, curr_cell, x, y);
                     strcat(dcc_error, add_error);
                     free(cell_buffer);
                     return 1;
                  }
                                 
               }
               else
                  next_cell = TRUE;
            }
            else
               pixel_mask = 0x0F;

            if (next_cell == FALSE)
            {
               // decode the pixels

               // read_pixel[] is a stack, where we "push" the pixel code
               read_pixel[0] = read_pixel[1] = 0;
               read_pixel[2] = read_pixel[3] = 0;
               last_pixel    = 0;
               nb_pix        = nb_pix_table[pixel_mask];
               if (nb_pix && dir->encoding_type_bitstream_size)
               {
                  if (dcc_read_bits( & dir->encoding_type_bitstream,
                                     1, FALSE, & encoding_type))
                  {
                     sprintf(add_error, "dcc_fill_pixel_buffer() :\n   "
                        "encoding_type bitstream, direction %i, frame %i, "
                        "curr_cell %i\n"
                        "   nb_pix = %i, curr_cell_x y = %i %i\n",
                         d, f, curr_cell, nb_pix, curr_cell_x, curr_cell_y);
                     strcat(dcc_error, add_error);
                     free(cell_buffer);
                     return 1;
                  }
               }
               else
                  encoding_type = 0;
               decoded_pix = 0;
               for (i=0; i < nb_pix; i++)
               {
                  if (encoding_type)
                  {
                     if (dcc_read_bits( & dir->raw_pixel_bitstream,
                                        8, FALSE, & read_pixel[i]))
                     {
                        sprintf(add_error, "dcc_fill_pixel_buffer() :\n   "
                           "raw_pixel bitstream, direction %i, frame %i, "
                           "curr_cell %i\n"
                           "   nb_pix = %i, curr_cell_x y = %i %i\n",
                           d, f, curr_cell, nb_pix, curr_cell_x, curr_cell_y);
                        strcat(dcc_error, add_error);
                        free(cell_buffer);
                        return 1;
                     }
                  }
                  else
                  {
                     read_pixel[i] = last_pixel;
                     if (dcc_read_bits(
                        & dir->pixel_code_and_displacment_bitstream,
                        4, FALSE, & pix_displ))
                     {
                        sprintf(add_error, "dcc_fill_pixel_buffer() :\n   "
                           "pixel_code_and_displacment bitstream, direction %i, frame %i, "
                           "curr_cell %i\n",
                            d, f, curr_cell);
                        strcat(dcc_error, add_error);
                        free(cell_buffer);
                        return 1;
                     }
                     read_pixel[i] += pix_displ;
                     while (pix_displ == 15)
                     {
                        if (dcc_read_bits(
                           & dir->pixel_code_and_displacment_bitstream,
                           4, FALSE, & pix_displ))
                        {
                           sprintf(add_error, "dcc_fill_pixel_buffer() :\n   "
                              "pixel_code_and_displacment bitstream, direction %i, frame %i, "
                              "curr_cell %i\n",
                               d, f, curr_cell);
                           strcat(dcc_error, add_error);
                           free(cell_buffer);
                           return 1;
                        }
                        read_pixel[i] += pix_displ;
                     }
                  }
                  if (read_pixel[i] == last_pixel)
                  {
                     read_pixel[i] = 0; // discard this pixel
                     i = nb_pix;        // stop the decoding of pixels
                  }
                  else
                  {
                     last_pixel = read_pixel[i];
                     decoded_pix++;
                  }
               }
               
               // we have the 4 pixels code for the new entry in pixel_buffer
               old_entry = cell_buffer[curr_cell];
               pb_idx++;
               if (pb_idx >= DCC_MAX_PB_ENTRY)
               {
                  sprintf(dcc_error, "dcc_fill_pixel_buffer() : "
                     "can't add a new entry in pixel buffer,\nmax is %i\n"
                     "direction %i, frame %i, curr_cell %i\n"
                     "   nb_pix = %i, curr_cell_x y = %i %i\n",
                     DCC_MAX_PB_ENTRY, d, f, curr_cell, nb_pix,
                     curr_cell_x, curr_cell_y);
                  free(cell_buffer);
                  return 1;
               }
               new_entry = & dir->pixel_buffer[pb_idx];
               curr_idx  = decoded_pix - 1; // we'll "pop" them
               for (i=0; i<4; i++)
               {
                  if (pixel_mask & (1 << i))
                  {
                     if (curr_idx >= 0) // if stack is not empty, pop it
                        new_entry->val[i] = (UBYTE) read_pixel[curr_idx--];
                     else // else pop a 0
                        new_entry->val[i] = 0;
                  }
                  else
                     new_entry->val[i] = old_entry->val[i];
               }
               cell_buffer[curr_cell]      = new_entry;
               new_entry->frame            = f;
               new_entry->frame_cell_index = x + (y * cell_w);
            }
         }
      }
   }

   // prepare the stage 2
   //    replace pixel codes in pixel_buffer by their true values
   for (i=0; i <= pb_idx; i++)
   {
      for (x=0; x<4; x++)
      {
         y = dir->pixel_buffer[i].val[x];
         dir->pixel_buffer[i].val[x] = dir->pixel_values[y];
      }
   }

   // end
   dir->pb_nb_entry = pb_idx + 1;
   free(cell_buffer);
   return 0;
}


// ==========================================================================
int dcc_save_frame(DCC_S * dcc, int d, int f, ALLEGRO_BITMAP * frm_bmp)
{
   DCC_FRAME_S * fptr = & dcc->frame[d][f];

   fptr->bmp = al_create_bitmap(al_get_bitmap_width(frm_bmp), al_get_bitmap_height(frm_bmp));
   if (fptr->bmp == NULL)
   {
      sprintf(dcc_error, "dcc_save_frame() : can't create final frame "
                         "bitmap of %i * %i pixels\n",
                         al_get_bitmap_width(frm_bmp), al_get_bitmap_height(frm_bmp));
      return 1;
   }
   /* Clear then copy: frm_bmp has transparent (alpha=0) background pixels.
    * a5_blit uses alpha blending, so transparent source pixels won't overwrite
    * uninitialized destination content. Clear first to ensure clean background. */
   a5_clear(fptr->bmp);
   a5_blit(frm_bmp, fptr->bmp, 0, 0, 0, 0, al_get_bitmap_width(frm_bmp), al_get_bitmap_height(frm_bmp));


#ifdef DCCINFO_SAVE_PNG
   {
      char    tmp[30];

      sprintf(tmp, "d%02i-f%03i.png", d, f);
      al_save_bitmap(tmp, frm_bmp);
   }
#endif

   return 0;
}


typedef struct DCC_INDEX_STATE {
   uint8_t *buffer, *mask, *frame_data, *frame_mask;
   int width, height;
   size_t area;
} DCC_INDEX_STATE;
static int dcc_index_rect(DCC_INDEX_STATE *state, int x, int y, int width, int height)
{
   if (!state->buffer) return 1;
   if (x < 0 || y < 0 || width <= 0 || height <= 0 || x > state->width-width || y > state->height-height)
   { snprintf(dcc_error,sizeof dcc_error,"DCC index observation: cell outside canvas\n"); return 0; }
   return 1;
}
static int dcc_index_fill(DCC_INDEX_STATE *state, int x, int y, int width, int height, uint8_t value, uint8_t written)
{
   int row;
   if (!state->buffer) return 1;
   if (!dcc_index_rect(state,x,y,width,height)) return 0;
   for (row = 0; row < height; ++row) {
      memset(state->buffer+(size_t)(y+row)*state->width+x,value,(size_t)width);
      memset(state->mask+(size_t)(y+row)*state->width+x,written,(size_t)width);
   }
   return 1;
}
static int dcc_index_copy(DCC_INDEX_STATE *state, uint8_t *destination, uint8_t *destination_mask,
                          int dx, int dy, int sx, int sy, int width, int height)
{
   int row, first = 0, step = 1, n;
   if (!state->buffer) return 1;
   if (!dcc_index_rect(state,dx,dy,width,height) || !dcc_index_rect(state,sx,sy,width,height)) return 0;
   if (destination == state->buffer && dy > sy) { first = height-1; step = -1; }
   for (n = 0, row = first; n < height; ++n, row += step) {
      size_t target = (size_t)(dy+row)*state->width+dx;
      size_t source = (size_t)(sy+row)*state->width+sx;
      memmove(destination+target,state->buffer+source,(size_t)width);
      memmove(destination_mask+target,state->mask+source,(size_t)width);
   }
   return 1;
}

// ==========================================================================
// stage 2 of the decompression of the direction frames
// return 0 on success, non-zero if error
int dcc_make_frames(DCC_S * dcc, int d)
{
   DCC_DIRECTION_S * dir = & dcc->direction[d];
   DCC_PB_ENTRY_S  * pbe = dir->pixel_buffer;
   DCC_FRAME_S     * frame;
   DCC_CELL_S      * buff_cell, * cell;
   UDWORD          pix;
   int             nb_cell, nb_bit,
                   cell_x, cell_y, cell_idx,
                   x, y, f, c;
   ALLEGRO_BITMAP  * frm_bmp = NULL;
   DCC_INDEX_STATE observed = {0};
   int result = 1, entries_used = 0;
   char            add_error[256];


   if (dcc->capture_indices)
   {
      observed.width = (int)dir->box.width; observed.height = (int)dir->box.height;
      observed.area = (size_t)observed.width*(size_t)observed.height;
      observed.buffer = calloc(observed.area,1); observed.mask = calloc(observed.area,1);
      observed.frame_data = calloc(observed.area,1); observed.frame_mask = calloc(observed.area,1);
      dcc->index_frames[d] = calloc((size_t)dcc->header.frames_per_dir,sizeof(DS1EDIT_INDEX_FRAME));
      if (!observed.buffer || !observed.mask || !observed.frame_data || !observed.frame_mask || !dcc->index_frames[d])
      { snprintf(dcc_error,sizeof dcc_error,"DCC: cannot allocate index observation\n"); goto done; }
   }
   // initialised the last_w & last_h of the buffer cells
   for (c=0; c < dir->nb_cells_w * dir->nb_cells_h; c++)
   {
      dir->buffer_ptr[c].last_w  = -1;
      dir->buffer_ptr[c].last_h  = -1;
   }

   // create the temp frame bitmap (size = current direction box)
   frm_bmp = al_create_bitmap(dir->box.width, dir->box.height);
   if (frm_bmp == NULL)
   {
      sprintf(dcc_error, "dcc_make_frames() : can't create tmp frame "
                         "bitmap of %i * %i pixels",
                         (int)dir->box.width, (int)dir->box.height
      );
      goto done;
   }
      
   // for all frames
   for (f=0; f < dcc->header.frames_per_dir; f++)
   {
      a5_clear(frm_bmp); // clear the final frame bitmap (to index 0)
      if (observed.buffer) { memset(observed.frame_data,0,observed.area); memset(observed.frame_mask,0,observed.area); }
      frame = & dcc->frame[d][f];
      nb_cell = frame->nb_cells_w * frame->nb_cells_h;

      // for all cells of this frame
      for (c=0; c < nb_cell; c++)
      {
         // frame cell
         cell = & frame->cell[c];

         // buffer cell
         cell_x    = cell->x0 / 4;
         cell_y    = cell->y0 / 4;
         cell_idx  = cell_x + (cell_y * dir->nb_cells_w);
         buff_cell = & dir->buffer_ptr[cell_idx];
         
         if (!dcc_index_rect(&observed,cell->x0,cell->y0,cell->w,cell->h)) goto done;
         // equal cell checks
         if (entries_used >= dir->pb_nb_entry || (pbe->frame != f) || (pbe->frame_cell_index != c))
         {
            // this buffer cell have an equalcell bit set to 1
            //    so either copy the frame cell or clear it
            
            if ((cell->w != buff_cell->last_w) || (cell->h != buff_cell->last_h))
            {
               // different sizes
               a5_clear(cell->bmp); // set all pixels of the frame cell to 0
               if (!dcc_index_fill(&observed,cell->x0,cell->y0,cell->w,cell->h,0,0)) goto done;
            }
            else
            {
               // same sizes
               
               // copy the old frame cell into its new position
               a5_blit(dir->bmp, dir->bmp,
                    buff_cell->last_x0, buff_cell->last_y0,
                    cell->x0, cell->y0,
                    cell->w, cell->h
               );

               if (!dcc_index_copy(&observed,observed.buffer,observed.mask,
                    cell->x0,cell->y0,buff_cell->last_x0,buff_cell->last_y0,cell->w,cell->h)) goto done;
               // copy it again, into the final frame bitmap
               a5_blit(cell->bmp, frm_bmp,
                    0, 0,
                    cell->x0, cell->y0,
                    cell->w, cell->h
               );
            }
         }
         else
         {
            // fill the frame cell with pixels
            
            if (pbe->val[0] == pbe->val[1])
            {
               // fill FRAME cell to color val[0]
               a5_clear_to_color(cell->bmp, pbe->val[0]);
               if (!dcc_index_fill(&observed,cell->x0,cell->y0,cell->w,cell->h,pbe->val[0],1)) goto done;
            }
            else
            {
               if (pbe->val[1] == pbe->val[2])
                  nb_bit = 1;
               else
                  nb_bit = 2;

               // fill FRAME cell with pixels
               //
               // Select the target and take the write lock once for the whole
               // cell. This used a5_putpixel, which switches the target twice
               // per pixel; once a display exists al_create_bitmap hands out
               // video bitmaps, and then every one of those pixels costs its
               // own texture lock. anim_update_gfx() runs at runtime as well
               // as at startup -- see editor/objects.c -- so this path really
               // does meet video bitmaps. dt1_all_zoom_make() measured the
               // same mistake at ~280 ms per block against ~0.4 ms locked.
               //
               // have_bmp stands in for the NULL check a5_putpixel used to do
               // per pixel: dcc_make_frame_cells() does not check the
               // al_create_sub_bitmap that fills in cell->bmp, so it really can
               // be NULL, and al_set_target_bitmap(NULL) is not survivable the
               // way a skipped putpixel was. The bitstream still has to be read
               // either way -- skipping the reads would desynchronise every
               // frame after this one.
               {
                  ALLEGRO_BITMAP *prev_target = al_get_target_bitmap();
                  ALLEGRO_LOCKED_REGION *cell_lock = NULL;
                  int have_bmp = (cell->bmp != NULL);

                  if (have_bmp)
                  {
                     al_set_target_bitmap(cell->bmp);
                     cell_lock = al_lock_bitmap(cell->bmp, ALLEGRO_PIXEL_FORMAT_ANY,
                                                ALLEGRO_LOCK_READWRITE);
                  }

               for (y=0; y < cell->h; y++)
               {
                  for (x=0; x < cell->w; x++)
                  {
                     if (dcc_read_bits(
                        & dcc->direction[d].pixel_code_and_displacment_bitstream,
                        nb_bit, FALSE, & pix))
                     {
                        sprintf(add_error, "dcc_make_frame() :\n   "
                           "pixel_code_and_displacment bitstream, direction %i, frame %i, "
                           "curr_cell %i\n",
                        d, pbe->frame, pbe->frame_cell_index);
                        strcat(dcc_error, add_error);
                        if (cell_lock != NULL)
                           al_unlock_bitmap(cell->bmp);
                        al_set_target_bitmap(prev_target);
                        goto done;
                     }
                     if (have_bmp)
                        al_put_pixel(x, y, pal_color(pbe->val[pix]));
                     if (observed.buffer) {
                        size_t position = (size_t)(cell->y0+y)*observed.width+cell->x0+x;
                        observed.buffer[position] = pbe->val[pix]; observed.mask[position] = 1;
                     }
                  }
               }

                  if (cell_lock != NULL)
                     al_unlock_bitmap(cell->bmp);
                  al_set_target_bitmap(prev_target);
               }
            }

            // copy the frame cell into the frame bitmap
            a5_blit(cell->bmp, frm_bmp,
                 0, 0,
                 cell->x0, cell->y0,
                 cell->w, cell->h
            );

            // next pixelbuffer entry
            pbe++; ++entries_used;
         }

         if (!dcc_index_copy(&observed,observed.frame_data,observed.frame_mask,
              cell->x0,cell->y0,cell->x0,cell->y0,cell->w,cell->h)) goto done;
         // for the buffer cell that was used by this frame cell,
         // save the width & size of the current frame cell
         // (needed for further tests about equalcell)
         buff_cell->last_w  = cell->w;
         buff_cell->last_h  = cell->h;

         // and save its origin, for further copy when equalcell
         buff_cell->last_x0 = cell->x0;
         buff_cell->last_y0 = cell->y0;
      }

      // save frame
      if (dcc_save_frame(dcc, d, f, frm_bmp)) goto done;
      if (observed.buffer)
      {
         DS1EDIT_INDEX_FRAME *snapshot = &dcc->index_frames[d][f];
         snapshot->width = snapshot->stride = observed.width; snapshot->height = observed.height;
         snapshot->origin_x = (int32_t)dir->box.xmin; snapshot->origin_y = (int32_t)dir->box.ymin;
         snapshot->frame = f; snapshot->direction = d; snapshot->source_flags = frame->bottom_up;
         snapshot->pixels_len = observed.area;
         snapshot->pixels = malloc(observed.area); snapshot->write_mask = malloc(observed.area);
         if (!snapshot->pixels || !snapshot->write_mask)
         { snprintf(dcc_error,sizeof dcc_error,"DCC: cannot save index observation\n"); goto done; }
         memcpy(snapshot->pixels,observed.frame_data,observed.area);
         memcpy(snapshot->write_mask,observed.frame_mask,observed.area);
      }
   }

   result = 0;
done:
   if (frm_bmp) al_destroy_bitmap(frm_bmp);
   free(observed.buffer); free(observed.mask); free(observed.frame_data); free(observed.frame_mask);
   return result;
}


// ==========================================================================
// read 1 direction bitstream
// return 0 on success, non-zero if error
int dcc_dir_bitstream(DCC_S * dcc, int d)
{
   DCC_BITSTREAM_S bs;
   int             f;
   char            add_error[80];
   
   // in case
   if (!dcc || d < 0 || d >= DCC_MAX_DIR || d >= dcc->header.directions)
   {
      sprintf(dcc_error, "dcc_dir_bitstream() : invalid direction, %i is "
                         "not in the range [0; %i]\n",
                         d, dcc ? dcc->header.directions : 0);
      return 1;
   }
   if (dcc->direction[d].decode_complete) return 0;
   if (dcc->direction[d].bmp != NULL)
   {
      snprintf(dcc_error, sizeof dcc_error, "dcc_dir_bitstream(): partial direction must be reloaded\n");
      return 1;
   }

   // init direction bitstream
   bs.cur_bit     = 0;
   bs.cur_bit_num = 0;
   bs.cur_byte    = 0;
   bs.data        = dcc->ptr + dcc->header.dir_offset[d];
   if (d == dcc->header.directions - 1)
      bs.size = (UDWORD)((uint64_t)(dcc->size - dcc->header.dir_offset[d])*8);
   else
      bs.size = (UDWORD)((uint64_t)(dcc->header.dir_offset[d + 1] -
                     dcc->header.dir_offset[d])*8);
   
   // read direction datas
   if (dcc_read_bits( & bs, 32, FALSE, & dcc->direction[d].outsize_coded))
   {
      sprintf(add_error, "direction %i, outsize_coded\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   
   if (dcc_read_bits( & bs, 2, FALSE, & dcc->direction[d].compression_flag))
   {
      sprintf(add_error, "direction %i, compression_flag\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   
   if (dcc_read_bits( & bs, 4, FALSE, & dcc->direction[d].variable0_bits))
   {
      sprintf(add_error, "direction %i, variable0_bits\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   
   if (dcc_read_bits( & bs, 4, FALSE, & dcc->direction[d].width_bits))
   {
      sprintf(add_error, "direction %i, width_bits\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   
   if (dcc_read_bits( & bs, 4, FALSE, & dcc->direction[d].height_bits))
   {
      sprintf(add_error, "direction %i, height_bits\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   
   if (dcc_read_bits( & bs, 4, FALSE, & dcc->direction[d].xoffset_bits))
   {
      sprintf(add_error, "direction %i, xoffset_bits\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   
   if (dcc_read_bits( & bs, 4, FALSE, & dcc->direction[d].yoffset_bits))
   {
      sprintf(add_error, "direction %i, yoffset_bits\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   
   if (dcc_read_bits( & bs, 4, FALSE, & dcc->direction[d].optional_bytes_bits))
   {
      sprintf(add_error, "direction %i, optional_bytes_bits\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   
   if (dcc_read_bits( & bs, 4, FALSE, & dcc->direction[d].coded_bytes_bits))
   {
      sprintf(add_error, "direction %i, coded_bytes_bits\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }

   
   // init direction box min & max (NOT ZERO !)
   dcc->direction[d].box.xmin = dcc->direction[d].box.ymin = LONG_MAX;
   dcc->direction[d].box.xmax = dcc->direction[d].box.ymax = LONG_MIN;

   
   // read frames header
   for (f=0; f < dcc->header.frames_per_dir; f++)
   {
      if (dcc_frame_header_bitstream(dcc, & bs, d, f))
      {
         sprintf(add_error, "direction %i, frames header\n", d);
         strcat(dcc_error, add_error);
         return 1;
      }

      // direction box
      if (dcc->frame[d][f].box.xmin < dcc->direction[d].box.xmin)
         dcc->direction[d].box.xmin = dcc->frame[d][f].box.xmin;

      if (dcc->frame[d][f].box.ymin < dcc->direction[d].box.ymin)
         dcc->direction[d].box.ymin = dcc->frame[d][f].box.ymin;

      if (dcc->frame[d][f].box.xmax > dcc->direction[d].box.xmax)
         dcc->direction[d].box.xmax = dcc->frame[d][f].box.xmax;

      if (dcc->frame[d][f].box.ymax > dcc->direction[d].box.ymax)
         dcc->direction[d].box.ymax = dcc->frame[d][f].box.ymax;
   }
   {
      int64_t width = (int64_t)dcc->direction[d].box.xmax-dcc->direction[d].box.xmin+1;
      int64_t height = (int64_t)dcc->direction[d].box.ymax-dcc->direction[d].box.ymin+1;
      if (width <= 0 || height <= 0 || width > INT_MAX || height > INT_MAX ||
          (uint64_t)width*height > DCC_INDEX_PIXEL_LIMIT/(uint64_t)dcc->header.frames_per_dir)
      { snprintf(dcc_error,sizeof dcc_error,"dcc_dir_bitstream(): invalid canvas/decode budget\n"); return 1; }
      dcc->direction[d].box.width = (long)width;
      dcc->direction[d].box.height = (long)height;
   }

   // optional bytes data
   if (dcc_optional_datas(dcc, & bs, d))
      return 1;
   
   // another bitstreams size
   if (dcc_other_bitstream_size(dcc, & bs, d))
      return 1;

   // pixel values key (256 bits)
   if (dcc_pixel_values_key(dcc, & bs, d))
      return 1;

   // Every declared substream must fit before any derived pointer is formed.
   {
      uint64_t declared = (uint64_t)dcc->direction[d].equal_cell_bitstream_size+
         dcc->direction[d].pixel_mask_bitstream_size+dcc->direction[d].encoding_type_bitstream_size+
         dcc->direction[d].raw_pixel_bitstream_size;
      if (bs.cur_bit_num > bs.size || declared > bs.size-bs.cur_bit_num)
      { snprintf(dcc_error,sizeof dcc_error,"dcc_dir_bitstream(): truncated declared substreams\n"); return 1; }
   }
   // init the other bitstreams
   dcc_init_dir_bitstream(dcc, & bs, d);

   // stage 1 : fill the pixelbuffer
   if (dcc_fill_pixel_buffer(dcc, d))
      return 1;

   // stage 2 : build the frames
   if (dcc_make_frames(dcc, d))
      return 1;

   // end
   if (dcc->direction[d].pixel_buffer)
   {
      free(dcc->direction[d].pixel_buffer);
      dcc->direction[d].pixel_buffer = NULL;
   }

   // check for not obvious decoding error
   if (dcc->direction[d].equal_cell_bitstream_size !=
       dcc->direction[d].equal_cell_bitstream.cur_bit_num)
   {
      sprintf(dcc_error, "direction %i, equal_cell bitstream not read completly while it should\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   if (dcc->direction[d].pixel_mask_bitstream_size !=
       dcc->direction[d].pixel_mask_bitstream.cur_bit_num)
   {
      sprintf(dcc_error, "direction %i, pixel_mask bitstream not read completly while it should\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   if (dcc->direction[d].encoding_type_bitstream_size !=
       dcc->direction[d].encoding_type_bitstream.cur_bit_num)
   {
      sprintf(dcc_error, "direction %i, encoding_type bitstream not read completly while it should\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   if (dcc->direction[d].pixel_code_and_displacment_bitstream.cur_bit_num + 7
        < dcc->direction[d].pixel_code_and_displacment_bitstream.size)
   {
      sprintf(dcc_error, "direction %i, pixel_code_and_displacment bitstream not read completly while it should\n", d);
      strcat(dcc_error, add_error);
      return 1;
   }
   dcc->direction[d].decode_complete = TRUE;
   
   return 0;
}


// ==========================================================================
// read dcc file header
int dcc_file_header(DCC_S *dcc)
{
   DCC_BITSTREAM_S bs = {0};
   DCC_HEADER_S parsed = {0};
   uint32_t frames, tag, final_size, offset;
   int i;
   if (!dcc || !dcc->ptr || dcc->size < 15 || (uint64_t)dcc->size > UINT32_MAX/8)
   { snprintf(dcc_error, sizeof dcc_error, "dcc_file_header(): invalid file buffer/size\n"); return 1; }
   if (dcc->header.already_decoded == TRUE) return 0;
   bs.data = dcc->ptr; bs.size = (UDWORD)((uint64_t)dcc->size*8);
   if (dcc_read_bytes(&bs,1,&parsed.file_signature) || dcc_read_bytes(&bs,1,&parsed.version) ||
       dcc_read_bytes(&bs,1,&parsed.directions) || dcc_read_bytes(&bs,4,&frames) ||
       dcc_read_bytes(&bs,4,&tag) || dcc_read_bytes(&bs,4,&final_size)) return 1;
   if (parsed.file_signature != 0x74 || parsed.version != 6 || tag != 1 ||
       !parsed.directions || parsed.directions > DCC_MAX_DIR || !frames || frames > DCC_MAX_FRAME ||
       15u+4u*parsed.directions > (uint64_t)dcc->size)
   { snprintf(dcc_error, sizeof dcc_error, "dcc_file_header(): invalid identity/counts\n"); return 1; }
   for (i = 0; i < parsed.directions; ++i)
   {
      if (dcc_read_bytes(&bs,4,&offset)) return 1;
      if (offset < 15u+4u*parsed.directions || offset >= (uint64_t)dcc->size ||
          (i && offset <= (uint64_t)parsed.dir_offset[i-1]))
      { snprintf(dcc_error, sizeof dcc_error, "dcc_file_header(): invalid direction offset\n"); return 1; }
      parsed.dir_offset[i] = (long)offset;
   }
   parsed.frames_per_dir = frames; parsed.tag = tag; parsed.final_dc6_size = final_size;
   parsed.already_decoded = TRUE;
   dcc->header = parsed; /* Bounds are established before publishing loop limits. */
   return 0;
}


// ==========================================================================
// read a dcc and decode it
// dir_bitfield is a bitfield : set the bit(s) for the direction(s) to decode
// return 0 on sucess, non-zero if error
int dcc_decode(DCC_S * dcc, long dir_bitfield)
{
   int d;
   
   // init the dcc_bits_width_table[]
   dcc_init();

   // init direction box min & max (NOT ZERO !)
   dcc->box.xmin = dcc->box.ymin = LONG_MAX;
   dcc->box.xmax = dcc->box.ymax = LONG_MIN;
   
   // file header
   if (dcc_file_header(dcc))
      return 1;
   
   // direction bitstream
   for (d=0; d<dcc->header.directions; d++)
   {
      if ((uint32_t)dir_bitfield & (UINT32_C(1) << d))
      {
         if (dcc_dir_bitstream(dcc, d))
            return 1;

         // dcc box
         if (dcc->direction[d].box.xmin < dcc->box.xmin)
            dcc->box.xmin = dcc->direction[d].box.xmin;

         if (dcc->direction[d].box.ymin < dcc->box.ymin)
            dcc->box.ymin = dcc->direction[d].box.ymin;

         if (dcc->direction[d].box.xmax > dcc->box.xmax)
            dcc->box.xmax = dcc->direction[d].box.xmax;

         if (dcc->direction[d].box.ymax > dcc->box.ymax)
            dcc->box.ymax = dcc->direction[d].box.ymax;
      }
   }
   dcc->box.width  = dcc->box.xmax - dcc->box.xmin + 1;
   dcc->box.height = dcc->box.ymax - dcc->box.ymin + 1;

   // end
   return 0;
}


// ==========================================================================
// output the dcc datas in a more usable form
void dcc_debug(DCC_S * dcc)
{
   int d, f, i;
  
   printf("file_signature = %i\n",  dcc->header.file_signature);
   printf("version        = %i\n",  dcc->header.version);
   printf("directions     = %i\n",  dcc->header.directions);
   printf("frames_per_dir = %li\n", dcc->header.frames_per_dir);
   printf("tag            = %li\n", dcc->header.tag);
   printf("final_dc6_size = %li bytes\n", dcc->header.final_dc6_size);

   printf("\nbox                = (%li, %li)  --->  (%li, %li)  =  %li * %li\n",
      dcc->box.xmin, dcc->box.ymin,
      dcc->box.xmax, dcc->box.ymax,
      dcc->box.width, dcc->box.height
   );

   for (d=0; d<dcc->header.directions; d++)
   {
      printf("\ndirection %2i\n", d);
      printf("   outsize_coded       = %li bytes\n", (long)dcc->direction[d].outsize_coded);
      printf("   compression_flag    = %li\n", (long)dcc->direction[d].compression_flag);
      printf("   variable0_bits      = %2lu  (%2i bits)\n", (unsigned long)dcc->direction[d].variable0_bits,      dcc_bits_width_table[dcc->direction[d].variable0_bits]);
      printf("   width_bits          = %2lu  (%2i bits)\n", (unsigned long)dcc->direction[d].width_bits,          dcc_bits_width_table[dcc->direction[d].width_bits]);
      printf("   height_bits         = %2lu  (%2i bits)\n", (unsigned long)dcc->direction[d].height_bits,         dcc_bits_width_table[dcc->direction[d].height_bits]);
      printf("   xoffset_bits        = %2lu  (%2i bits)\n", (unsigned long)dcc->direction[d].xoffset_bits,        dcc_bits_width_table[dcc->direction[d].xoffset_bits]);
      printf("   yoffset_bits        = %2lu  (%2i bits)\n", (unsigned long)dcc->direction[d].yoffset_bits,        dcc_bits_width_table[dcc->direction[d].yoffset_bits]);
      printf("   optional_bytes_bits = %2lu  (%2i bits)\n", (unsigned long)dcc->direction[d].optional_bytes_bits, dcc_bits_width_table[dcc->direction[d].optional_bytes_bits]);
      printf("   coded_bytes_bits    = %2lu  (%2i bits)\n", (unsigned long)dcc->direction[d].coded_bytes_bits,    dcc_bits_width_table[dcc->direction[d].coded_bytes_bits]);
      printf("   box                 = (%li, %li)  --->  (%li, %li)  =  %li * %li\n",
         dcc->direction[d].box.xmin,
         dcc->direction[d].box.ymin,
         dcc->direction[d].box.xmax,
         dcc->direction[d].box.ymax,
         dcc->direction[d].box.width,
         dcc->direction[d].box.height
      );
      printf("   cells               = %i * %i = %i\n",
         dcc->direction[d].nb_cells_w,
         dcc->direction[d].nb_cells_h,
         dcc->direction[d].nb_cells_w * dcc->direction[d].nb_cells_h
      );
      printf("   CVDCC.DLL offsets   = %li, %li (in version < 3.0)\n\n",
         dcc->direction[d].box.xmin,
         dcc->direction[d].box.ymax
      );
      printf("   equal_cell_bitstream_size       = %8li bits (read %8li)\n", (long)dcc->direction[d].equal_cell_bitstream_size, (long)dcc->direction[d].equal_cell_bitstream.cur_bit_num);
      printf("   pixel_mask_bitstream_size       = %8li bits (read %8li)\n", (long)dcc->direction[d].pixel_mask_bitstream_size, (long)dcc->direction[d].pixel_mask_bitstream.cur_bit_num);
      printf("   encoding_type_bitstream_size    = %8li bits (read %8li)\n", (long)dcc->direction[d].encoding_type_bitstream_size, (long)dcc->direction[d].encoding_type_bitstream.cur_bit_num);
      printf("   raw_pixel_bitstream_size        = %8li bits (read %8li)\n", (long)dcc->direction[d].raw_pixel_bitstream_size, (long)dcc->direction[d].raw_pixel_bitstream.cur_bit_num);
      printf("   pixel_code_and_displacment.size = %8li bits (read %8li)\n", (long)dcc->direction[d].pixel_code_and_displacment_bitstream.size, (long)dcc->direction[d].pixel_code_and_displacment_bitstream.cur_bit_num);

      printf("\n   pixel_values :\n");
      for (i=0; i < 256; i++)
      {
         printf(" %3i", dcc->direction[d].pixel_values[i]);
         if ( ! ((i+1) % 16))
            printf("\n");
      }

      for (f=0; f<dcc->header.frames_per_dir; f++)
      {
         printf("\n   frame %3i\n", f);

         if (dcc->direction[d].variable0_bits)
            printf("      variable0      = %lu\n", (unsigned long)dcc->frame[d][f].variable0);

         if (dcc->direction[d].width_bits)
            printf("      width          = %lu\n", (unsigned long)dcc->frame[d][f].width);

         if (dcc->direction[d].height_bits)
            printf("      height         = %lu\n", (unsigned long)dcc->frame[d][f].height);

         if (dcc->direction[d].xoffset_bits)
            printf("      xoffset        = %li\n", dcc->frame[d][f].xoffset);

         if (dcc->direction[d].yoffset_bits)
            printf("      yoffset        = %li\n", dcc->frame[d][f].yoffset);

         if (dcc->direction[d].optional_bytes_bits)
            printf("      optional_bytes = %lu\n", (unsigned long)dcc->frame[d][f].optional_bytes);

         if (dcc->direction[d].coded_bytes_bits)
            printf("      coded_bytes    = %lu\n", (unsigned long)dcc->frame[d][f].coded_bytes);

         printf("      bottom_up      = %li\n", (long)dcc->frame[d][f].bottom_up);
         printf("      box            = (%li, %li)  --->  (%li, %li)  =  %li * %li\n",
            dcc->frame[d][f].box.xmin,
            dcc->frame[d][f].box.ymin,
            dcc->frame[d][f].box.xmax,
            dcc->frame[d][f].box.ymax,
            dcc->frame[d][f].box.width,
            dcc->frame[d][f].box.height
         );

         printf("      box2           = (%li, %li)  --->  (%li, %li)  =  %li * %li\n",
            dcc->frame[d][f].box.xmin - dcc->direction[d].box.xmin,
            dcc->frame[d][f].box.ymin - dcc->direction[d].box.ymin,
            dcc->frame[d][f].box.xmax - dcc->direction[d].box.xmin,
            dcc->frame[d][f].box.ymax - dcc->direction[d].box.ymin,
            dcc->frame[d][f].box.width,
            dcc->frame[d][f].box.height
         );

         printf("      cells          = %i * %i = %i\n",
            dcc->frame[d][f].nb_cells_w,
            dcc->frame[d][f].nb_cells_h,
            dcc->frame[d][f].nb_cells_w * dcc->frame[d][f].nb_cells_h
         );

         printf("      1st cell0_x, y = %li, %li\n",
            (long)dcc->frame[d][f].cell[0].x0,
            (long)dcc->frame[d][f].cell[0].y0
         );

         if (dcc->frame[d][f].optional_bytes)
         {
            printf("      optional datas =");
            for (i=0; i < (int) dcc->frame[d][f].optional_bytes; i++)
               printf(" %02X", dcc->frame[d][f].optional_bytes_data[i]);
            printf("\n");
         }
      }
   }
   printf("\ndcc_error[] :\n%s", dcc_error);
}


// ==========================================================================
// copy the file from disk into mem
// return NULL on error, check dcc_error in this case
// if success, return a pointer on a DCC_S structure
//    it's up to you to free the memory at the end of the program
//    with the help of dcc_destroy()
DCC_S * dcc_disk_load(char * dcc_name)
{
   DCC_S * dcc;
   FILE  * in;
   int   size;

   // open file
   in = fopen(dcc_name, "rb");
   if (in == NULL)
   {
      sprintf(dcc_error, "dcc_disk_load() : can't open %s\n", dcc_name);
      return NULL;
   }

   // malloc
   size = sizeof(DCC_S);
   dcc = (DCC_S *) malloc(size);
   if (dcc == NULL)
   {
      sprintf(dcc_error, "dcc_disk_load() : can't allocate %i bytes (main struct) "
                         "for %s\n", size, dcc_name);
      fclose(in);
      return NULL;
   }
   memset(dcc, 0, size);

   // get size of the file
   fseek(in, 0, SEEK_END);
   dcc->size = ftell(in);
   if (dcc->size < 0)
   {
      sprintf(dcc_error, "dcc_disk_load() : ftell() have return %li "
                         "for %s\n", dcc->size, dcc_name);
      fclose(in);
      free(dcc);
      return NULL;
   }
   fseek(in, 0, SEEK_SET);

   // buffer for the copy in mem
   dcc->ptr = (UBYTE *) malloc(dcc->size);
   if (dcc->ptr == NULL)
   {
      sprintf(dcc_error, "dcc_disk_load() : can't allocate %li bytes (buffer) "
                         "for %s\n", dcc->size, dcc_name);
      fclose(in);
      free(dcc);
      return NULL;
   }
   
   // fill buffer
   fread(dcc->ptr, dcc->size, 1, in);

   // end
   fclose(in);
   return dcc;
}


// ==========================================================================
// copy the file from mem into mem
// (this function make a copy of the buffer you give)
// return NULL on error, check dcc_error in this case
// if success, return a pointer on a DCC_S structure
//    it's up to you to free the memory at the end of the program
//    with the help of dcc_destroy()
DCC_S * dcc_mem_load(void * mem_ptr, int mem_size)
{
   DCC_S * dcc;
   int   size;

   // malloc
   size = sizeof(DCC_S);
   dcc = (DCC_S *) malloc(size);
   if (dcc == NULL)
   {
      sprintf(dcc_error, "dcc_mem_load() : can't allocate %i bytes "
         "(main struct)\n", size);
      return NULL;
   }
   memset(dcc, 0, size);

   // get size of the file
   dcc->size = mem_size;
   if (dcc->size < 0)
   {
      sprintf(dcc_error, "dcc_mem_load() : size is %i bytes\n", mem_size);
      free(dcc);
      return NULL;
   }

   // buffer for the copy in mem
   dcc->ptr = (UBYTE *) malloc(dcc->size);
   if (dcc->ptr == NULL)
   {
      sprintf(dcc_error, "dcc_mem_load() : can't allocate %li bytes "
         "(buffer)\n", dcc->size);
      free(dcc);
      return NULL;
   }
   
   // fill buffer
   memcpy(dcc->ptr, mem_ptr, mem_size);

   // end
   return dcc;
}


// ==========================================================================
// free a dcc from memory
void dcc_destroy(DCC_S * dcc)
{
   int d, f, nb_cell, i;

   
   if (dcc == NULL)
      return;

   // free the copy of the file in mem
   if (dcc->ptr != NULL)
   {
      free(dcc->ptr);
      dcc->ptr = NULL;
   }

   // free datas in all directions
   for (d=0; d < dcc->header.directions; d++)
   {
      ds1edit_index_frames_free(dcc->index_frames[d],(size_t)dcc->header.frames_per_dir);
      dcc->index_frames[d] = NULL;
      // free datas in all frames for this direction
      for (f=0; f < dcc->header.frames_per_dir; f++)
      {
         // free optional bytes, if any
         if (dcc->frame[d][f].optional_bytes_data)
         {
            free(dcc->frame[d][f].optional_bytes_data);
            dcc->frame[d][f].optional_bytes_data = NULL;
         }

         // free frame cells & sub-bitmaps
         if (dcc->frame[d][f].cell)
         {
            nb_cell = dcc->frame[d][f].nb_cells_w * dcc->frame[d][f].nb_cells_h;
            for (i=0; i < nb_cell; i++)
               if (dcc->frame[d][f].cell[i].bmp)
                  al_destroy_bitmap(dcc->frame[d][f].cell[i].bmp);

            free(dcc->frame[d][f].cell);
            dcc->frame[d][f].cell = NULL;
         }

         //destroy frame bitmap
         if (dcc->frame[d][f].bmp)
            al_destroy_bitmap(dcc->frame[d][f].bmp);
      }

      // free pixels buffer
      if (dcc->direction[d].pixel_buffer)
      {
         free(dcc->direction[d].pixel_buffer);
         dcc->direction[d].pixel_buffer = NULL;
      }

      // destroy buffer cells & sub-bitmaps
      if (dcc->direction[d].buffer_ptr)
      {
         nb_cell = dcc->direction[d].nb_cells_w * dcc->direction[d].nb_cells_h;
         for (i=0; i < nb_cell; i++)
            if (dcc->direction[d].buffer_ptr[i].bmp)
               al_destroy_bitmap(dcc->direction[d].buffer_ptr[i].bmp);
               
         free(dcc->direction[d].buffer_ptr);
         dcc->direction[d].buffer_ptr = NULL;
      }

      // destroy buffer bitmap
      if (dcc->direction[d].bmp)
         al_destroy_bitmap(dcc->direction[d].bmp);
   }

   // free general structure of this dcc
   free(dcc);
}

int dcc_decode_indices(const void *bytes, size_t len, int direction,
    DS1EDIT_INDEX_FRAME **frames, size_t *count, char *error, size_t cap)
{
   DCC_S *dcc = NULL;
   DS1EDIT_INDEX_FRAME *result = NULL;
   size_t number = 0, f, row;
   int flags, success = 0;
   if (frames) *frames = NULL;
   if (count) *count = 0;
   if (error && cap) error[0] = 0;
   if (!frames || !count || !bytes || len > INT_MAX || len < 15 || direction < 0 || direction >= DCC_MAX_DIR)
   { if (error && cap) snprintf(error,cap,"DCC: invalid raw decode request"); return 0; }
   if (!al_is_system_installed())
   { if (error && cap) snprintf(error,cap,"DCC: initialized memory bitmap runtime unavailable"); return 0; }
   dcc = dcc_mem_load((void *)bytes,(int)len);
   if (!dcc) goto done;
   if (dcc_file_header(dcc)) goto done;
   if (direction >= dcc->header.directions)
   { snprintf(dcc_error,sizeof dcc_error,"DCC: direction outside file"); goto done; }
   dcc->capture_indices = 1;
   flags = al_get_new_bitmap_flags(); al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
   success = dcc_decode(dcc,(long)(UINT32_C(1) << direction)) == 0;
   al_set_new_bitmap_flags(flags);
   if (!success) goto done;
   success = 0;
   number = (size_t)dcc->header.frames_per_dir;
   result = calloc(number,sizeof *result);
   if (!result) { snprintf(dcc_error,sizeof dcc_error,"DCC: cannot allocate output frames"); goto done; }
   for (f = 0; f < number; ++f)
   {
      DCC_FRAME_S *source = &dcc->frame[direction][f];
      DS1EDIT_INDEX_FRAME *captured = &dcc->index_frames[direction][f];
      size_t x = (size_t)(source->box.xmin-dcc->direction[direction].box.xmin);
      size_t y = (size_t)(source->box.ymin-dcc->direction[direction].box.ymin);
      DS1EDIT_INDEX_FRAME *out = &result[f];
      out->width = out->stride = (int32_t)source->width; out->height = (int32_t)source->height;
      out->origin_x = (int32_t)source->box.xmin; out->origin_y = (int32_t)source->box.ymin;
      out->source_flags = source->bottom_up; out->direction = direction; out->frame = (int32_t)f;
      out->pixels_len = (size_t)out->width*(size_t)out->height;
      out->pixels = malloc(out->pixels_len); out->write_mask = malloc(out->pixels_len);
      if (!out->pixels || !out->write_mask)
      { snprintf(dcc_error,sizeof dcc_error,"DCC: cannot allocate cropped frame"); goto done; }
      for (row = 0; row < (size_t)out->height; ++row)
      {
         size_t offset = (y+row)*(size_t)captured->stride+x;
         memcpy(out->pixels+row*out->stride,captured->pixels+offset,(size_t)out->width);
         memcpy(out->write_mask+row*out->stride,captured->write_mask+offset,(size_t)out->width);
      }
   }
   *frames = result; *count = number; result = NULL; success = 1;
done:
   if (!success && error && cap) snprintf(error,cap,"%s",dcc_error[0] ? dcc_error : "DCC decode unavailable");
   ds1edit_index_frames_free(result,number);
   dcc_destroy(dcc);
   return success;
}
