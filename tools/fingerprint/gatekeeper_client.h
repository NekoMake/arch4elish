/* SPDX-License-Identifier: Apache-2.0 */
/* Keymaster Gatekeeper request envelope and transport-neutral client. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "gatekeeper_protocol.h"

#define GATEKEEPER_ENROLL_COMMAND 0x21001U
#define GATEKEEPER_VERIFY_COMMAND 0x21002U
#define GATEKEEPER_MAX_MESSAGE 0xa000U

typedef int (*gatekeeper_send_fn)(void *context,
				  const void *request, size_t request_size,
				  void *response, size_t response_size,
				  size_t *response_out);

struct gatekeeper_client {
	gatekeeper_send_fn send;
	void *context;
};

int gatekeeper_client_enroll(struct gatekeeper_client *client,
			     uint32_t user_id,
			     const void *current_handle,
			     size_t current_handle_size,
			     const void *current_password,
			     size_t current_password_size,
			     const void *desired_password,
			     size_t desired_password_size,
			     void **new_handle, size_t *new_handle_size,
			     uint32_t *retry_timeout_ms);

int gatekeeper_client_verify(struct gatekeeper_client *client,
			     uint32_t user_id, uint64_t challenge,
			     const void *enrolled_handle,
			     size_t enrolled_handle_size,
			     const void *password, size_t password_size,
			     struct gatekeeper_hw_auth_token *token,
			     uint32_t *retry_timeout_ms);
