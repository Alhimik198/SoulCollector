#pragma once

#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

#define SPF_PLUGIN_API_VERSION 1u
#define SPF_MSG_REQUEST_API 0x53504601u

/**
 * Callback invoked when Python calls a native command registered by an external SKSE plugin.
 * Return heap/static UTF-8 JSON into `out_json_buf` (null-terminated, truncated to `out_buf_cap`).
 * Return `true` on success, `false` on error.
 */
typedef bool (*SPF_CommandCallback)(
	const char* args_json,
	char*       out_json_buf,
	uint32_t    out_buf_cap,
	void*       user_data);

typedef struct SPF_PluginApiV1
{
	uint32_t api_version;

	bool (*register_plugin)(const char* plugin_id, const char* version);

	bool (*register_command)(
		const char*         plugin_id,
		const char*         command_name,
		const char*         doc,
		const char*         signature_json,
		SPF_CommandCallback callback,
		void*               user_data);

	bool (*emit_event)(const char* event_name, const char* source, const char* payload_json);

	bool (*is_runtime_ready)(void);
} SPF_PluginApiV1;

#ifdef __cplusplus
}
#endif
