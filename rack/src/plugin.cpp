#include "plugin.hpp"
#include "te2.h"

Plugin* pluginInstance;

void init(Plugin* p) {
	pluginInstance = p;
	// The te2.h header is maintained by hand against the Rust library;
	// refuse silently-corrupt parameter passing if they ever drift.
	if (te2_abi_version() != TE2_ABI_VERSION
		|| te2_params_size() != sizeof(te2_params)) {
		WARN("RE-DEEMER: te2 ABI mismatch (lib v%u size %zu, header v%u size %zu)",
			te2_abi_version(), te2_params_size(),
			(unsigned) TE2_ABI_VERSION, sizeof(te2_params));
	}
	p->addModel(modelReDeemer);
}
