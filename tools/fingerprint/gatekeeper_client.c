/* SPDX-License-Identifier: Apache-2.0 */
/* Keymaster Gatekeeper request envelope and transport-neutral client. */

#include "gatekeeper_client.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static int send_request(struct gatekeeper_client *client, uint32_t command,
			const uint8_t *payload, size_t payload_size,
			uint8_t *response, size_t response_size,
			UsefulBufC *response_payload,
			uint32_t *retry_timeout_ms)
{
	uint8_t request[GATEKEEPER_MAX_MESSAGE] = { 0 };
	size_t request_size;
	size_t response_out = 0;
	uint32_t payload_out;
	int32_t status;
	int ret;

	if (!client || !client->send || !payload || !payload_size ||
	    !response || response_size < 8 || !response_payload)
		return -EINVAL;
	if (payload_size > sizeof(request) - sizeof(command))
		return -E2BIG;
	memcpy(request, &command, sizeof(command));
	memcpy(request + sizeof(command), payload, payload_size);
	/* KeymasterUtils::sendCmd() aligns the response address, but passes
	 * command + encoded CBOR to QSEECom with its exact, unpadded length.
	 * Padding the request itself makes the TA's old QCBOR decoder return
	 * QCBOR_ERR_EXTRA_BYTES (16). */
	request_size = sizeof(command) + payload_size;
	ret = client->send(client->context, request, request_size,
			   response, response_size, &response_out);
	memset(request, 0, sizeof(request));
	if (ret)
		return ret < 0 ? ret : -EIO;
	if (response_out < sizeof(status))
		return -EBADMSG;
	memcpy(&status, response, sizeof(status));
	if (status > 0) {
		if (retry_timeout_ms)
			*retry_timeout_ms = (uint32_t)status;
		return -EAGAIN;
	}
	if (status < 0)
		return status;
	if (response_out < 2 * sizeof(uint32_t))
		return -EBADMSG;
	memcpy(&payload_out, response + sizeof(status), sizeof(payload_out));
	if (payload_out > response_out - 2 * sizeof(uint32_t))
		return -EBADMSG;
	response_payload->ptr = response + 2 * sizeof(uint32_t);
	response_payload->len = payload_out;
	return 0;
}

int gatekeeper_client_enroll(struct gatekeeper_client *client,
			     uint32_t user_id,
			     const void *current_handle,
			     size_t current_handle_size,
			     const void *current_password,
			     size_t current_password_size,
			     const void *desired_password,
			     size_t desired_password_size,
			     void **new_handle, size_t *new_handle_size,
			     uint32_t *retry_timeout_ms)
{
	uint8_t payload[GATEKEEPER_MAX_MESSAGE] = { 0 };
	uint8_t response[GATEKEEPER_MAX_MESSAGE] = { 0 };
	size_t payload_size = 0;
	UsefulBufC response_payload;
	UsefulBufC handle;
	void *copy;
	int ret;

	if (!new_handle || !new_handle_size ||
	    (!desired_password && desired_password_size))
		return -EINVAL;
	*new_handle = NULL;
	*new_handle_size = 0;
	if (retry_timeout_ms)
		*retry_timeout_ms = 0;
	ret = gatekeeper_encode_enroll(
		user_id,
		(UsefulBufC) { current_handle, current_handle_size },
		(UsefulBufC) { current_password, current_password_size },
		(UsefulBufC) { desired_password, desired_password_size },
		(UsefulBuf) { payload, sizeof(payload) }, &payload_size);
	if (ret)
		goto out;
	ret = send_request(client, GATEKEEPER_ENROLL_COMMAND,
			   payload, payload_size, response, sizeof(response),
			   &response_payload, retry_timeout_ms);
	if (ret)
		goto out;
	ret = gatekeeper_decode_enroll_response(response_payload, &handle);
	if (ret)
		goto out;
	copy = malloc(handle.len);
	if (!copy) {
		ret = -ENOMEM;
		goto out;
	}
	memcpy(copy, handle.ptr, handle.len);
	*new_handle = copy;
	*new_handle_size = handle.len;
out:
	memset(payload, 0, sizeof(payload));
	memset(response, 0, sizeof(response));
	return ret;
}

int gatekeeper_client_verify(struct gatekeeper_client *client,
			     uint32_t user_id, uint64_t challenge,
			     const void *enrolled_handle,
			     size_t enrolled_handle_size,
			     const void *password, size_t password_size,
			     struct gatekeeper_hw_auth_token *token,
			     uint32_t *retry_timeout_ms)
{
	uint8_t payload[GATEKEEPER_MAX_MESSAGE] = { 0 };
	uint8_t response[GATEKEEPER_MAX_MESSAGE] = { 0 };
	size_t payload_size = 0;
	UsefulBufC response_payload;
	int ret;

	if (!token || (!enrolled_handle && enrolled_handle_size) ||
	    (!password && password_size))
		return -EINVAL;
	memset(token, 0, sizeof(*token));
	if (retry_timeout_ms)
		*retry_timeout_ms = 0;
	ret = gatekeeper_encode_verify(
		user_id, challenge,
		(UsefulBufC) { enrolled_handle, enrolled_handle_size },
		(UsefulBufC) { password, password_size },
		(UsefulBuf) { payload, sizeof(payload) }, &payload_size);
	if (ret)
		goto out;
	ret = send_request(client, GATEKEEPER_VERIFY_COMMAND,
			   payload, payload_size, response, sizeof(response),
			   &response_payload, retry_timeout_ms);
	if (ret)
		goto out;
	ret = gatekeeper_decode_verify_response(response_payload, token);
out:
	memset(payload, 0, sizeof(payload));
	memset(response, 0, sizeof(response));
	return ret;
}
