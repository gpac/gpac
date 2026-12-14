/*
 *			GPAC - Multimedia Framework C SDK
 *
 *			Authors: Jean Le Feuvre
 *			Copyright (c) Telecom ParisTech 2000-2026
 *					All rights reserved
 *
 *  This file is part of GPAC / IETF RTP/RTSP/SDP sub-project
 *
 *  GPAC is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU Lesser General Public License as published by
 *  the Free Software Foundation; either version 2, or (at your option)
 *  any later version.
 *
 *  GPAC is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU Lesser General Public License for more details.
 *
 *  You should have received a copy of the GNU Lesser General Public
 *  License along with this library; see the file COPYING.  If not, write to
 *  the Free Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
 *
 */

#include <gpac/internal/ietf_dev.h>

#ifndef GPAC_DISABLE_STREAMING

#include <gpac/token.h>

#define RTSP_INVALID_CONTENT_LENGTH	0xFFFFFFFF

GF_Err gf_rtsp_read_reply(GF_RTSPSession *sess)
{
	GF_Err e;
	u32 res, body_size = 0;
	u32 BodyStart = 0;

	if (!sess || !sess->tcp_buffer) return GF_BAD_PARAM;

	//fetch more data on the socket if needed
	while (1) {
		if (sess->CurrentPos > sess->CurrentSize) {
			sess->CurrentPos = sess->CurrentSize = 0;
			sess->tcp_buffer[0] = 0;
			BodyStart = 0;
		}
		//Locate header / body
		if (!BodyStart) gf_rtsp_get_body_info(sess, &BodyStart, &body_size, GF_FALSE);

		if (BodyStart) {
			//enough data
			res = sess->CurrentSize - sess->CurrentPos;
			if (!body_size || ((res >= BodyStart) && ((res - BodyStart) >= body_size))) {
				//done
				break;
			}
			//message cannot fit in our buffer (or invalid content length), drop it
			if ((BodyStart > sess->SockBufferSize) || (body_size > sess->SockBufferSize - BodyStart)) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_RTP, ("[RTSP] Invalid or too large content length %u (buffer size %u), discarding message\n", body_size, sess->SockBufferSize));
				sess->CurrentPos = sess->CurrentSize = 0;
				sess->tcp_buffer[0] = 0;
				return GF_BUFFER_TOO_SMALL;
			}
		}
		//this is the tricky part: if we do NOT have a body start -> we refill
		e = gf_rtsp_refill_buffer(sess);
		if (e) {
			//we have a buffer, nothing to follow and this is an http tunnel, this means no '=' at the end of the base64 string
			//assume we got the entire message
			if ((e==GF_IP_NETWORK_EMPTY) && (sess->CurrentPos<sess->CurrentSize) && (sess->tunnel_mode==RTSP_HTTP_SERVER)) {
				return GF_OK;
			}
			return e;
		}
	}
	return GF_OK;
}

u32 gf_rtsp_parse_content_length(const char *value, u32 len);

/*parses a Content-Length value of at most len bytes: decimal digits, optionally surrounded by spaces or tabs, ending with CR, LF, NUL or len.
Returns RTSP_INVALID_CONTENT_LENGTH for empty, negative, malformed or out of range values, so that the message is refused*/
u32 gf_rtsp_parse_content_length(const char *value, u32 len)
{
	u32 i = 0, v = 0, nb_digits = 0;

	if (!value) return RTSP_INVALID_CONTENT_LENGTH;
	while ((i<len) && ((value[i]==' ') || (value[i]=='\t'))) i++;
	while ((i<len) && (value[i]>='0') && (value[i]<='9')) {
		u32 d = (u32) (value[i] - '0');
		//value does not fit on 32 bits
		if (v > (0xFFFFFFFF - d) / 10) return RTSP_INVALID_CONTENT_LENGTH;
		v = v*10 + d;
		nb_digits++;
		i++;
	}
	if (!nb_digits) return RTSP_INVALID_CONTENT_LENGTH;
	while ((i<len) && ((value[i]==' ') || (value[i]=='\t'))) i++;
	if ((i<len) && (value[i]!='\r') && (value[i]!='\n') && (value[i]!=0)) return RTSP_INVALID_CONTENT_LENGTH;
	return v;
}

void gf_rtsp_get_body_info(GF_RTSPSession *sess, u32 *body_start, u32 *body_size, Bool skip_tunnel)
{
	s32 start;
	u32 avail, hdr_end, pos;
	Bool found = GF_FALSE;
	char *buffer;

	*body_start = *body_size = 0;
	if (!sess || !sess->tcp_buffer || (sess->CurrentPos >= sess->CurrentSize)) return;

	avail = sess->CurrentSize - sess->CurrentPos;
	buffer = sess->tcp_buffer + sess->CurrentPos;
	if (!skip_tunnel && (sess->tunnel_mode==RTSP_HTTP_SERVER)) {
		start = gf_token_find(buffer, 0, avail, "=");
		if (start<=0) return;
		*body_start = start + 1;
		if (((u32) (start + 1) < avail) && (buffer[start+1]=='='))
			*body_start += 1;
		return;
	}
	start = gf_token_find(buffer, 0, avail, "\r\n\r\n");
	if (start<=0) return;
	//if found add the 2 "\r\n" and parse it
	*body_start = start + 4;

	//no body expected for POST (HTTP tunnel)
	if (!strncmp(buffer, "POST ", 5)) return;

	//get the content length: only look at header lines, i.e. after the first line and before the empty line
	hdr_end = (u32) start;
	pos = 0;
	while ((pos < hdr_end) && (buffer[pos] != '\n')) pos++;
	while (pos < hdr_end) {
		//skip '\n'
		pos++;
		if ((hdr_end - pos > 14) && !strnicmp(buffer+pos, "Content-Length", 14) && (buffer[pos+14]==':')) {
			u32 cl = gf_rtsp_parse_content_length(buffer+pos+15, hdr_end - pos - 15);
			//conflicting values, refuse the message
			if (found && (cl != *body_size)) cl = RTSP_INVALID_CONTENT_LENGTH;
			*body_size = cl;
			found = GF_TRUE;
		}
		while ((pos < hdr_end) && (buffer[pos] != '\n')) pos++;
	}
}


GF_Err gf_rtsp_refill_buffer(GF_RTSPSession *sess)
{
	GF_Err e;
	u32 res;

	if (!sess) return GF_BAD_PARAM;
	if (!sess->connection) return GF_IP_NETWORK_EMPTY;

	if (sess->CurrentPos >= sess->CurrentSize) {
		sess->CurrentPos = sess->CurrentSize = 0;
		return gf_rtsp_fill_buffer(sess);
	}

	//move pending data at the beginning of the buffer
	res = sess->CurrentSize - sess->CurrentPos;
	if (sess->CurrentPos > 0) memmove(sess->tcp_buffer, sess->tcp_buffer + sess->CurrentPos, res);
	sess->CurrentPos = 0;
	sess->CurrentSize = res;
	sess->tcp_buffer[sess->CurrentSize] = 0;

	//buffer is full and the message is still not complete, it will never fit: drop it
	if (sess->CurrentSize >= sess->SockBufferSize) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_RTP, ("[RTSP] Message larger than buffer size %u, discarding\n", sess->SockBufferSize));
		sess->CurrentPos = sess->CurrentSize = 0;
		sess->tcp_buffer[0] = 0;
		return GF_BUFFER_TOO_SMALL;
	}

	//now read from current pos
	res = 0;
	e = gf_rstp_do_read_sock(sess, (sess->tunnel_mode==RTSP_HTTP_SERVER) ? sess->http : sess->connection, sess->tcp_buffer + sess->CurrentSize, sess->SockBufferSize - sess->CurrentSize, &res);

	if (!e) {
		if (res > sess->SockBufferSize - sess->CurrentSize) {
			sess->CurrentPos = sess->CurrentSize = 0;
			e = GF_IO_ERR;
		} else {
			sess->CurrentSize += res;
		}
	}
	sess->tcp_buffer[sess->CurrentSize] = 0;
	return e;
}

GF_Err gf_rtsp_fill_buffer(GF_RTSPSession *sess)
{
	GF_Err e = GF_OK;

	if (!sess->connection) return GF_IP_NETWORK_EMPTY;

	if (sess->CurrentPos > sess->CurrentSize) {
		sess->CurrentPos = sess->CurrentSize = 0;
	}
	if (sess->CurrentSize == sess->CurrentPos) {
		if (sess->tunnel_mode==RTSP_HTTP_SERVER) {
			e = gf_rstp_do_read_sock(sess, sess->http, sess->tcp_buffer, sess->SockBufferSize, &sess->CurrentSize);
		} else {
			e = gf_rstp_do_read_sock(sess, sess->connection, sess->tcp_buffer, sess->SockBufferSize, &sess->CurrentSize);
		}
		sess->CurrentPos = 0;
		if (!e && (sess->CurrentSize > sess->SockBufferSize)) e = GF_IO_ERR;
		if (e) sess->CurrentSize = 0;
		sess->tcp_buffer[sess->CurrentSize] = 0;
	} else if (!sess->CurrentSize) e = GF_IP_NETWORK_EMPTY;
	return e;
}


GF_RTSPTransport *gf_rtsp_transport_parse(u8 *buffer)
{
	Bool IsFirst;
	char buf[100], param_name[100], param_val[100];
	s32 pos, nPos;
	u32 v1, v2;
	GF_RTSPTransport *tmp;
	if (!buffer) return NULL;
	//only support for RTP/AVP for now
	if (strnicmp(buffer, "RTP/AVP", 7) && strnicmp(buffer, "RTP/SAVP", 8)) return NULL;

	GF_SAFEALLOC(tmp, GF_RTSPTransport);
	if (!tmp) return NULL;

	IsFirst = GF_TRUE;
	pos = 0;
	while (1) {
		pos = gf_token_get(buffer, pos, " ;", buf, 100);
		if (pos <= 0) break;
		if (strstr(buf, "=")) {
			nPos = gf_token_get(buf, 0, "=", param_name, 100);
			/*nPos = */gf_token_get(buf, nPos, "=", param_val, 100);
		} else {
			gf_strcpy(param_name, buf);
		}

		//very first param is the profile
		if (IsFirst) {
			tmp->Profile = gf_strdup(param_name);
			IsFirst = GF_FALSE;
			continue;
		}

		if (!stricmp(param_name, "destination")) {
			if (tmp->destination) gf_free(tmp->destination);
			tmp->destination = gf_strdup(param_val);
		}
		else if (!stricmp(param_name, "source")) {
			if (tmp->source) gf_free(tmp->source);
			tmp->source = gf_strdup(param_val);
		}
		else if (!stricmp(param_name, "unicast")) tmp->IsUnicast = GF_TRUE;
		else if (!stricmp(param_name, "RECORD")) tmp->IsRecord = GF_TRUE;
		else if (!stricmp(param_name, "append")) tmp->Append = GF_TRUE;
		else if (!stricmp(param_name, "interleaved")) {
			u32 rID, rcID;
			tmp->IsInterleaved = GF_TRUE;
			if (sscanf(param_val, "%u-%u", &rID, &rcID) == 1) {
				sscanf(param_val, "%u", &rID);
				tmp->rtcpID = tmp->rtpID = (u8) rID;
			} else {
				tmp->rtpID = (u8) rID;
				tmp->rtcpID = (u8) rcID;
			}
		}
		else if (!stricmp(param_name, "layers")) sscanf(param_val, "%u", &tmp->MulticastLayers);
		else if (!stricmp(param_name, "ttl")) sscanf(param_val, "%c	", &tmp->TTL);
		else if (!stricmp(param_name, "port")) {
			sscanf(param_val, "%u-%u", &v1, &v2);
			tmp->port_first = (u16) v1;
			tmp->port_last = (u16) v2;
		}
		/*do not use %hud here, broken on Win32 (sscanf returns 1)*/
		else if (!stricmp(param_name, "server_port")) {
			sscanf(param_val, "%d-%d", &v1, &v2);
			tmp->port_first = (u16) v1;
			tmp->port_last = (u16) v2;
		}
		/*do not use %hud here, broken on Win32 (sscanf returns 1)*/
		else if (!stricmp(param_name, "client_port")) {
			sscanf(param_val, "%d-%d", &v1, &v2);
			tmp->client_port_first = (u16) v1;
			tmp->client_port_last = (u16) v2;
		}
		else if (!stricmp(param_name, "ssrc")) sscanf(param_val, "%X", &tmp->SSRC);
	}
	return tmp;
}



GF_Err gf_rtsp_parse_header(u8 *buffer, u32 BufferSize, u32 BodyStart, GF_RTSPCommand *com, GF_RTSPResponse *rsp)
{
	char LineBuffer[1024];
	char HeaderBuf[100], ValBuf[1024], temp[400];
	s32 Pos, LinePos;
	u32 HeaderLine;

	//then parse the full header
	LinePos = 0;
	ValBuf[0] = 0;
	gf_strcpy(HeaderBuf, "");
	while (1) {
		LinePos = gf_token_get_line(buffer, LinePos, BufferSize, LineBuffer, 1024);
		if (LinePos <= 0) return GF_REMOTE_SERVICE_ERROR;

		//extract field header and value. Warning: some params (transport, ..) may be on several lines
		Pos = gf_token_get(LineBuffer, 0, ":\r\n", temp, 400);

		//end of header
		if (Pos <= 0) {
			HeaderLine = 2;
		}
		//this is a header
		else if (LineBuffer[0] != ' ') {
			HeaderLine = 1;
		} else {
			Pos = gf_token_get(LineBuffer, 0, ", \r\n", temp, 400);
			//end of header - process any pending one
			if (Pos <= 0) {
				HeaderLine = 2;
			} else {
				if (sizeof(ValBuf)-strlen(ValBuf) < strlen(temp)+3)
					return GF_REMOTE_SERVICE_ERROR;
				//n-line value - append
				gf_strcat(ValBuf, "\r\n");
				gf_strcat(ValBuf, temp);
				continue;
			}
		}
		//process current value
		if (HeaderLine && strlen(HeaderBuf)) {
			if (rsp) {
				gf_rtsp_set_response_value(rsp, HeaderBuf, ValBuf);
			}
			else {
				gf_rtsp_set_command_value(com, HeaderBuf, ValBuf);
			}
		}
		//done with the header
		if ( (HeaderLine == 2) || ((u32) LinePos >= BodyStart) ) return GF_OK;

		//process current line - a header name not fitting in our buffer is not a known header, ignore it rather than truncating it
		if (strlen(temp) >= sizeof(HeaderBuf)) {
			HeaderBuf[0] = 0;
			ValBuf[0] = 0;
			continue;
		}
		gf_strcpy(HeaderBuf, temp);

		//skip ':'
		if (LineBuffer[Pos] == ':') Pos += 1;
		//a server should normally reply with a space, but check it
		if (LineBuffer[Pos] == ' ') Pos += 1;
		/*!! empty value !! - DSS may send these for CSeq if something goes wrong*/
		if (!strcmp(LineBuffer+Pos, "\r\n")) {
			HeaderBuf[0] = 0;
			continue;
		}
		Pos = gf_token_get(LineBuffer, Pos, "\r\n", ValBuf, 400);
		if (Pos <= 0) break;

	}
	//if we get here we haven't reached the BodyStart
	return GF_REMOTE_SERVICE_ERROR;
}


GF_EXPORT
const char *gf_rtsp_nc_to_string(u32 ErrCode)
{
	switch (ErrCode) {
	case NC_RTSP_Continue:
		return "Continue";
	case NC_RTSP_OK:
		return "OK";
	case NC_RTSP_Created:
		return "Created";
	case NC_RTSP_Low_on_Storage_Space:
		return "Low on Storage Space";
	case NC_RTSP_Multiple_Choice:
		return "Multiple Choice";
	case NC_RTSP_Moved_Permanently:
		return "Moved Permanently";
	case NC_RTSP_Moved_Temporarily:
		return "Moved Temporarily";
	case NC_RTSP_See_Other:
		return "See Other";
	case NC_RTSP_Use_Proxy:
		return "Use Proxy";
	case NC_RTSP_Bad_Request:
		return "Bad Request";
	case NC_RTSP_Unauthorized:
		return "Unauthorized";
	case NC_RTSP_Payment_Required:
		return "Payment Required";
	case NC_RTSP_Forbidden:
		return "Forbidden";
	case NC_RTSP_Not_Found:
		return "Not Found";
	case NC_RTSP_Method_Not_Allowed:
		return "Method Not Allowed";
	case NC_RTSP_Not_Acceptable:
		return "Not Acceptable";
	case NC_RTSP_Proxy_Authentication_Required:
		return "Proxy Authentication Required";
	case NC_RTSP_Request_Timeout:
		return "Request Timeout";
	case NC_RTSP_Gone:
		return "Gone";
	case NC_RTSP_Length_Required:
		return "Length Required";
	case NC_RTSP_Precondition_Failed:
		return "Precondition Failed";
	case NC_RTSP_Request_Entity_Too_Large:
		return "Request Entity Too Large";
	case NC_RTSP_Request_URI_Too_Long:
		return "Request URI Too Long";
	case NC_RTSP_Unsupported_Media_Type:
		return "Unsupported Media Type";
	case NC_RTSP_Invalid_parameter:
		return "Invalid parameter";
	case NC_RTSP_Illegal_Conference_Identifier:
		return "Illegal Conference Identifier";
	case NC_RTSP_Not_Enough_Bandwidth:
		return "Not Enough Bandwidth";
	case NC_RTSP_Session_Not_Found:
		return "Session Not Found";
	case NC_RTSP_Method_Not_Valid_In_This_State:
		return "Method Not Valid In This State";
	case NC_RTSP_Header_Field_Not_Valid:
		return "Header Field Not Valid";
	case NC_RTSP_Invalid_Range:
		return "Invalid Range";
	case NC_RTSP_Parameter_Is_ReadOnly:
		return "Parameter Is Read-Only";
	case NC_RTSP_Aggregate_Operation_Not_Allowed:
		return "Aggregate Operation Not Allowed";
	case NC_RTSP_Only_Aggregate_Operation_Allowed:
		return "Only Aggregate Operation Allowed";
	case NC_RTSP_Unsupported_Transport:
		return "Unsupported Transport";
	case NC_RTSP_Destination_Unreachable:
		return "Destination Unreachable";
	case NC_RTSP_Internal_Server_Error:
		return "Internal Server Error";
	case NC_RTSP_Bad_Gateway:
		return "Bad Gateway";
	case NC_RTSP_Service_Unavailable:
		return "Service Unavailable";
	case NC_RTSP_Gateway_Timeout:
		return "Gateway Timeout";
	case NC_RTSP_RTSP_Version_Not_Supported:
		return "RTSP Version Not Supported";
	case NC_RTSP_Option_not_support:
		return "Option not support";

	case NC_RTSP_Not_Implemented:
	default:
		return "Not Implemented";
	}
}

#endif /*GPAC_DISABLE_STREAMING*/
