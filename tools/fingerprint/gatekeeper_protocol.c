/* SPDX-License-Identifier: Apache-2.0 */
/* QCBOR protocol used by the sheng Gatekeeper HAL. */

#include "gatekeeper_protocol.h"

#include <errno.h>
#include <limits.h>
#include <string.h>

#include "qcbor/qcbor_encode.h"
#include "qcbor/qcbor_spiffy_decode.h"

static int encode_result(QCBORError error)
{
	if (error == QCBOR_SUCCESS)
		return 0;
	if (error == QCBOR_ERR_BUFFER_TOO_SMALL)
		return -ENOSPC;
	return -EINVAL;
}

static int finish_encode(QCBOREncodeContext *context, UsefulBuf *output,
			 size_t *output_len)
{
	UsefulBufC encoded;
	QCBORError error;

	error = QCBOREncode_Finish(context, &encoded);
	if (error != QCBOR_SUCCESS)
		return encode_result(error);
	*output_len = encoded.len;
	(void)output;
	return 0;
}

int gatekeeper_encode_enroll(uint32_t user_id, UsefulBufC current_handle,
				UsefulBufC current_password,
				UsefulBufC desired_password,
				UsefulBuf output, size_t *output_len)
{
	QCBOREncodeContext context;

	if (!output_len || (!output.ptr && output.len) ||
	    (!current_handle.ptr && current_handle.len) ||
	    (!current_password.ptr && current_password.len) ||
	    (!desired_password.ptr && desired_password.len) ||
	    (!!current_handle.len != !!current_password.len))
		return -EINVAL;
	QCBOREncode_Init(&context, output);
	QCBOREncode_OpenMap(&context);
	QCBOREncode_AddUInt64ToMapN(&context, 3, user_id);
	if (current_handle.len) {
		QCBOREncode_AddBytesToMapN(&context, 5, current_handle);
		QCBOREncode_AddBytesToMapN(&context, 7, current_password);
	}
	QCBOREncode_AddBytesToMapN(&context, 8, desired_password);
	QCBOREncode_CloseMap(&context);
	return finish_encode(&context, &output, output_len);
}

int gatekeeper_encode_verify(uint32_t user_id, uint64_t challenge,
				UsefulBufC enrolled_handle, UsefulBufC password,
				UsefulBuf output, size_t *output_len)
{
	QCBOREncodeContext context;

	if (!output_len || (!output.ptr && output.len) ||
	    (!enrolled_handle.ptr && enrolled_handle.len) ||
	    (!password.ptr && password.len))
		return -EINVAL;
	QCBOREncode_Init(&context, output);
	QCBOREncode_OpenMap(&context);
	QCBOREncode_AddUInt64ToMapN(&context, 3, user_id);
	QCBOREncode_AddUInt64ToMapN(&context, 4, challenge);
	QCBOREncode_AddBytesToMapN(&context, 6, enrolled_handle);
	QCBOREncode_AddBytesToMapN(&context, 9, password);
	QCBOREncode_CloseMap(&context);
	return finish_encode(&context, &output, output_len);
}

static int begin_decode(UsefulBufC payload, QCBORDecodeContext *context)
{
	if (!payload.ptr || !payload.len)
		return -EINVAL;
	QCBORDecode_Init(context, payload, QCBOR_DECODE_MODE_NORMAL);
	QCBORDecode_EnterMap(context, NULL);
	return 0;
}

int gatekeeper_decode_enroll_response(UsefulBufC payload,
				UsefulBufC *password_handle)
{
	QCBORDecodeContext context;
	QCBORError error;
	UsefulBufC handle = NULLUsefulBufC;

	if (!password_handle)
		return -EINVAL;
	*password_handle = NULLUsefulBufC;
	if (begin_decode(payload, &context))
		return -EINVAL;
	QCBORDecode_GetByteStringInMapN(&context, 6, &handle);
	QCBORDecode_ExitMap(&context);
	error = QCBORDecode_Finish(&context);
	if (error != QCBOR_SUCCESS || !handle.ptr || !handle.len)
		return -EBADMSG;
	*password_handle = handle;
	return 0;
}

/* The Gatekeeper deserializer assigns every decoded scalar directly
 * into the packed hw_auth_token_t.  On sheng/arm64 all integer fields are
 * therefore little-endian; the HMAC covers exactly those first 37 bytes. */
static void store_le64(uint8_t *destination, uint64_t value)
{
	for (unsigned int index = 0; index < 8; index++)
		destination[index] = (uint8_t)(value >> (index * 8));
}

static void store_le32(uint8_t *destination, uint32_t value)
{
	for (unsigned int index = 0; index < 4; index++)
		destination[index] = (uint8_t)(value >> (index * 8));
}

int gatekeeper_decode_verify_response(UsefulBufC payload,
				struct gatekeeper_hw_auth_token *token)
{
	QCBORDecodeContext context;
	QCBORError error;
	UsefulBufC hmac = NULLUsefulBufC;
	uint64_t challenge = 0;
	uint64_t user_id = 0;
	uint64_t authenticator_id = 0;
	uint64_t timestamp = 0;
	uint64_t version = 0;
	uint64_t authenticator_type = 0;

	if (!token)
		return -EINVAL;
	memset(token, 0, sizeof(*token));
	if (begin_decode(payload, &context))
		return -EINVAL;
	QCBORDecode_GetUInt64InMapN(&context, 11, &version);
	QCBORDecode_GetUInt64InMapN(&context, 4, &challenge);
	QCBORDecode_GetUInt64InMapN(&context, 12, &user_id);
	QCBORDecode_GetUInt64InMapN(&context, 13, &authenticator_id);
	QCBORDecode_GetUInt64InMapN(&context, 14, &authenticator_type);
	QCBORDecode_GetUInt64InMapN(&context, 15, &timestamp);
	QCBORDecode_GetByteStringInMapN(&context, 16, &hmac);
	QCBORDecode_ExitMap(&context);
	error = QCBORDecode_Finish(&context);
	if (error != QCBOR_SUCCESS || version > UINT8_MAX ||
	    authenticator_type > UINT32_MAX || !hmac.ptr || hmac.len != 32)
		return -EBADMSG;

	token->bytes[0] = (uint8_t)version;
	store_le64(token->bytes + 1, challenge);
	store_le64(token->bytes + 9, user_id);
	store_le64(token->bytes + 17, authenticator_id);
	store_le32(token->bytes + 25, (uint32_t)authenticator_type);
	store_le64(token->bytes + 29, timestamp);
	memcpy(token->bytes + 37, hmac.ptr, 32);
	return 0;
}
