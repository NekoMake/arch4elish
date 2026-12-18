/* SPDX-License-Identifier: Apache-2.0 */
/* QCBOR protocol used by the sheng Gatekeeper HAL. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "qcbor/UsefulBuf.h"

#define GATEKEEPER_HAT_SIZE 69U

/* Gatekeeper's packed hw_auth_token_t uses the sheng host ABI: all scalar
 * fields are little-endian and are followed by the 32-byte HMAC. */
struct gatekeeper_hw_auth_token {
	uint8_t bytes[GATEKEEPER_HAT_SIZE];
};

int gatekeeper_encode_enroll(uint32_t user_id, UsefulBufC current_handle,
				UsefulBufC current_password,
				UsefulBufC desired_password,
				UsefulBuf output, size_t *output_len);

int gatekeeper_encode_verify(uint32_t user_id, uint64_t challenge,
				UsefulBufC enrolled_handle, UsefulBufC password,
				UsefulBuf output, size_t *output_len);

int gatekeeper_decode_enroll_response(UsefulBufC payload,
				UsefulBufC *password_handle);

int gatekeeper_decode_verify_response(UsefulBufC payload,
				struct gatekeeper_hw_auth_token *token);
