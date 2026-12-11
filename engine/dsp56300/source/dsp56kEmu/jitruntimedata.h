#pragma once

#include "types.h"

namespace dsp56k
{
	constexpr TWord g_pcInvalid = 0xffffffff;

	struct JitRuntimeData
	{
		TWord m_pMemWriteAddress = g_pcInvalid;
		TWord m_pMemWriteValue = 0;
		// set by a block whose P words in bridged memory no longer match the code it was compiled from (see
		// JitConfig::guardBridgedCode): the block left without running anything, Jit::handleStaleCode recompiles it
		TWord m_staleCodePc = g_pcInvalid;
	};
}
