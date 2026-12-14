/********************************************************************
 *                                                                  *
 * THIS FILE IS PART OF THE OggVorbis SOFTWARE CODEC SOURCE CODE.   *
 * USE, DISTRIBUTION AND REPRODUCTION OF THIS LIBRARY SOURCE IS     *
 * GOVERNED BY A BSD-STYLE SOURCE LICENSE INCLUDED WITH THIS SOURCE *
 * IN 'COPYING'. PLEASE READ THESE TERMS BEFORE DISTRIBUTING.       *
 *                                                                  *
 * THE OggVorbis SOURCE CODE IS (C) COPYRIGHT 1994-2002             *
 * by the Xiph.Org Foundation http://www.xiph.org/                  *
 *                                                                  *
 ********************************************************************

 function: code raw [Vorbis] packets into framed OggSquish stream and
           decode Ogg streams back into raw packets

 note: The CRC code is directly derived from public domain code by
 Ross Williams (ross@guest.adelaide.edu.au).  See docs/framing.html
 for details.

 ********************************************************************/


#ifndef _GF_OGG_H_
#define _GF_OGG_H_

#include <gpac/tools.h>

#ifndef GPAC_DISABLE_OGG

#ifdef GPAC_EXTERNAL_LIBOGG
#include <ogg/ogg.h>
#else

/*DON'T CLASH WITH OFFICIAL OGG IF ALREADY INCLUDED*/
#ifndef _OGG_H

/*
 * Native MSVC builds use the bundled Ogg symbols for their legacy codec
 * libraries. Keep the namespace for builds using external codec dependencies.
 */
#if !defined(_MSC_VER) || defined(GPAC_HAVE_CONFIG_H)
#define oggpack_readinit         gf_oggpack_readinit
#define oggpackB_readinit        gf_oggpackB_readinit
#define oggpack_adv              gf_oggpack_adv
#define oggpack_read             gf_oggpack_read
#define oggpackB_read            gf_oggpackB_read
#define ogg_page_version         gf_ogg_page_version
#define ogg_page_continued       gf_ogg_page_continued
#define ogg_page_bos             gf_ogg_page_bos
#define ogg_page_eos             gf_ogg_page_eos
#define ogg_page_granulepos      gf_ogg_page_granulepos
#define ogg_page_serialno        gf_ogg_page_serialno
#define ogg_page_pageno          gf_ogg_page_pageno
#define ogg_stream_init          gf_ogg_stream_init
#define ogg_stream_clear         gf_ogg_stream_clear
#define ogg_page_checksum_set    gf_ogg_page_checksum_set
#define ogg_stream_packetin      gf_ogg_stream_packetin
#define ogg_stream_flush         gf_ogg_stream_flush
#define ogg_stream_pageout       gf_ogg_stream_pageout
#define ogg_sync_init            gf_ogg_sync_init
#define ogg_sync_clear           gf_ogg_sync_clear
#define ogg_sync_buffer          gf_ogg_sync_buffer
#define ogg_sync_wrote           gf_ogg_sync_wrote
#define ogg_sync_pageseek        gf_ogg_sync_pageseek
#define ogg_sync_pageout         gf_ogg_sync_pageout
#define ogg_stream_pagein        gf_ogg_stream_pagein
#define ogg_stream_packetout     gf_ogg_stream_packetout
#define ogg_stream_packetpeek    gf_ogg_stream_packetpeek

#ifdef GPAC_CONFIG_WIN32
#define oggpack_writeinit        gf_oggpack_writeinit
#define oggpack_writetrunc       gf_oggpack_writetrunc
#define oggpack_write            gf_oggpack_write
#define oggpack_reset            gf_oggpack_reset
#define oggpack_writeclear       gf_oggpack_writeclear
#define oggpack_look             gf_oggpack_look
#define oggpack_bytes            gf_oggpack_bytes
#define oggpack_get_buffer       gf_oggpack_get_buffer
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	s32 endbyte;
	s32  endbit;

	u8 *buffer;
	u8 *ptr;
	s32 storage;
} oggpack_buffer;

/* ogg_page is used to encapsulate the data in one Ogg bitstream page *****/

typedef struct {
	u8 *header;
	s32 header_len;
	u8 *body;
	s32 body_len;
} ogg_page;

/* ogg_stream_state contains the current encode/decode state of a logical
   Ogg bitstream **********************************************************/

typedef struct {
	unsigned char   *body_data;    /* bytes from packet bodies */
	s32    body_storage;          /* storage elements allocated */
	s32    body_fill;             /* elements stored; fill mark */
	s32    body_returned;         /* elements of fill returned */


	s32     *lacing_vals;      /* The values that will go to the segment table */
	s64 *granule_vals; /* granulepos values for headers. Not compact
				this way, but it is simple coupled to the
				lacing fifo */
	s32    lacing_storage;
	s32    lacing_fill;
	s32    lacing_packet;
	s32    lacing_returned;

	unsigned char    header[282];      /* working space for header encode */
	s32              header_fill;

	s32     e_o_s;          /* set when we have buffered the last packet in the
                             logical bitstream */
	s32     b_o_s;          /* set after we've written the initial page
                             of a logical bitstream */
	s32    serialno;
	s32    pageno;
	s64  packetno;      /* sequence number for decode; the framing
                             knows where there's a hole in the data,
                             but we need coupling so that the codec
                             (which is in a separate abstraction
                             layer) also knows about the gap */
	s64   granulepos;

} ogg_stream_state;

/* ogg_packet is used to encapsulate the data and metadata belonging
   to a single raw Ogg/Vorbis packet *************************************/

typedef struct {
	u8 *packet;
	s32  bytes;
	s32  b_o_s;
	s32  e_o_s;

	s64  granulepos;

	s64  packetno;     /* sequence number for decode; the framing
				knows where there's a hole in the data,
				but we need coupling so that the codec
				(which is in a separate abstraction
				layer) also knows about the gap */
} ogg_packet;

typedef struct {
	u8 *data;
	s32 storage;
	s32 fill;
	s32 returned;

	s32 unsynced;
	s32 headerbytes;
	s32 bodybytes;
} ogg_sync_state;



/* Ogg BITSTREAM PRIMITIVES: bitstream ************************/

void oggpack_writeinit(oggpack_buffer *b);
void oggpack_writetrunc(oggpack_buffer *b,s32 bits);
void oggpack_writealign(oggpack_buffer *b);
void oggpack_writecopy(oggpack_buffer *b,void *source,s32 bits);
void oggpack_reset(oggpack_buffer *b);
void oggpack_writeclear(oggpack_buffer *b);
void oggpack_readinit(oggpack_buffer *b,u8 *buf,s32 bytes);
void oggpack_write(oggpack_buffer *b,u32 value,s32 bits);
s32 oggpack_look(oggpack_buffer *b,s32 bits);
s32 oggpack_look1(oggpack_buffer *b);
void oggpack_adv(oggpack_buffer *b,s32 bits);
void oggpack_adv1(oggpack_buffer *b);
s32 oggpack_read(oggpack_buffer *b,s32 bits);
s32 oggpack_read1(oggpack_buffer *b);
s32 oggpack_bytes(oggpack_buffer *b);
s32 oggpack_bits(oggpack_buffer *b);
u8 *oggpack_get_buffer(oggpack_buffer *b);

void oggpackB_writeinit(oggpack_buffer *b);
void oggpackB_writetrunc(oggpack_buffer *b,s32 bits);
void oggpackB_writealign(oggpack_buffer *b);
void oggpackB_writecopy(oggpack_buffer *b,void *source,s32 bits);
void oggpackB_reset(oggpack_buffer *b);
void oggpackB_writeclear(oggpack_buffer *b);
void oggpackB_readinit(oggpack_buffer *b,u8 *buf,s32 bytes);
void oggpackB_write(oggpack_buffer *b,u32 value,s32 bits);
s32 oggpackB_look(oggpack_buffer *b,s32 bits);
s32 oggpackB_look1(oggpack_buffer *b);
void oggpackB_adv(oggpack_buffer *b,s32 bits);
void oggpackB_adv1(oggpack_buffer *b);
s32 oggpackB_read(oggpack_buffer *b,s32 bits);
s32 oggpackB_read1(oggpack_buffer *b);
s32 oggpackB_bytes(oggpack_buffer *b);
s32 oggpackB_bits(oggpack_buffer *b);
u8 *oggpackB_get_buffer(oggpack_buffer *b);

/* Ogg BITSTREAM PRIMITIVES: encoding **************************/

s32 ogg_stream_packetin(ogg_stream_state *os, ogg_packet *op);
s32 ogg_stream_pageout(ogg_stream_state *os, ogg_page *og);
s32 ogg_stream_flush(ogg_stream_state *os, ogg_page *og);

/* Ogg BITSTREAM PRIMITIVES: decoding **************************/

s32 ogg_sync_init(ogg_sync_state *oy);
s32 ogg_sync_clear(ogg_sync_state *oy);
s32 ogg_sync_reset(ogg_sync_state *oy);
s32 ogg_sync_destroy(ogg_sync_state *oy);

u8 *ogg_sync_buffer(ogg_sync_state *oy, s32 size);
s32 ogg_sync_wrote(ogg_sync_state *oy, s32 bytes);
s32 ogg_sync_pageseek(ogg_sync_state *oy,ogg_page *og);
s32 ogg_sync_pageout(ogg_sync_state *oy, ogg_page *og);
s32 ogg_stream_pagein(ogg_stream_state *os, ogg_page *og);
s32 ogg_stream_packetout(ogg_stream_state *os,ogg_packet *op);
s32 ogg_stream_packetpeek(ogg_stream_state *os,ogg_packet *op);

/* Ogg BITSTREAM PRIMITIVES: general ***************************/

s32 ogg_stream_init(ogg_stream_state *os,s32 serialno);
s32 ogg_stream_clear(ogg_stream_state *os);
s32 ogg_stream_reset(ogg_stream_state *os);
s32 ogg_stream_reset_serialno(ogg_stream_state *os,s32 serialno);
s32 ogg_stream_destroy(ogg_stream_state *os);
s32 ogg_stream_eos(ogg_stream_state *os);
void ogg_page_checksum_set(ogg_page *og);
s32 ogg_page_version(ogg_page *og);
s32 ogg_page_continued(ogg_page *og);
s32 ogg_page_bos(ogg_page *og);
s32 ogg_page_eos(ogg_page *og);
s64 ogg_page_granulepos(ogg_page *og);
s32 ogg_page_serialno(ogg_page *og);
s32 ogg_page_pageno(ogg_page *og);
s32 ogg_page_packets(ogg_page *og);

void ogg_packet_clear(ogg_packet *op);


#ifdef __cplusplus
}
#endif


#endif	/*_OGG_H*/

#endif /* GPAC_EXTERNAL_LIBOGG */

#endif /*GPAC_DISABLE_OGG*/

#endif	/*_GF_OGG_H_*/
