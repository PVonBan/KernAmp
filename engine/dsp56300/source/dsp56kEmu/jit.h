#pragma once

#include <memory>

#include "types.h"

#include <set>
#include <vector>
#include <unordered_map>

#include "debuggerinterface.h"

#include "jitblockchain.h"
#include "jitcacheentry.h"
#include "jitconfig.h"
#include "jitdspmode.h"
#include "jitruntimedata.h"
#include "jittrampoline.h"

namespace asmjit
{
	inline namespace ASMJIT_ABI_NAMESPACE
	{
		class JitRuntime;
		class CodeHolder;
	}
}

namespace dsp56k
{
	struct DspRegs;
	struct JitBlockInfo;
	class DSP;
	class JitBlock;
	class JitProfilingSupport;
	struct JitBlockEmitter;

	class Jit final
	{
	public:
		explicit Jit(DSP& _dsp);
		~Jit();

		DSP& dsp() { return m_dsp; }

		void exec(const TWord _pc)
		{
			m_currentChain->exec(_pc);
		}

		static Jit* toJitPtr(DspRegs* _regs);
		void notifyProgramMemWrite(const TWord _offset);

		// JitConfig::guardBridgedCode: a block found its code changed and left without running; recompile it
		bool hasStaleCode() const { return m_runtimeData.m_staleCodePc != g_pcInvalid; }
		void handleStaleCode();
		uint64_t getStaleCodeCount() const { return m_staleCodeCount; }
		// fork (KernAmp, round C, measurement): blocks generated so far
		uint64_t getBlocksCreated() const { return m_blocksCreated; }
		void countBlockCreated() { ++m_blocksCreated; }

		// EXPERIMENT: blocks that may still be compiled before the budget is renewed (-1 = no limit). Without budget an
		// instruction outside any loop and interrupt vector is interpreted instead, and compiled on a later visit.
		void setCompileBudget(const int _n) { m_compileBudget = _n; }
		bool compileBudgetSpent() const { return m_compileBudget == 0; }
		void spendCompileBudget() { if(m_compileBudget > 0) --m_compileBudget; }
		uint64_t getInterpretedCount() const { return m_interpreted; }

		void run(TWord _pc) noexcept;
		void runCheckPMemWrite(TWord _pc) noexcept;
		void runCheckPMemWriteAndModeChange(TWord _pc) noexcept;
		void runCheckModeChange(TWord _pc) noexcept;
		void runCheckLoopEnd(TWord _pc) noexcept;

		const JitConfig& getConfig() const { return m_config; }
		JitConfig getConfig(TWord _pc) const;
		void setConfig(const JitConfig& _config) { m_config = _config; }
		void resetHW();
		const std::map<TWord, TWord>& getLoops() const { return m_loops; }
		const std::set< TWord>& getLoopEnds() const { return m_loopEnds; }

		static TJitFunc updateRunFunc(const JitCacheEntry& e);

		auto* getRuntime() { return m_rt; }
		auto& getRuntimeData() { return m_runtimeData; }
		const auto& getVolatileP()  { return m_volatileP; }
		void addVolatileP(TWord _pc) { m_volatileP.insert(_pc); }
		auto* getProfilingSupport() const { return m_profiling.get(); }

		bool isVolatileP(const TWord _pc) const
		{
			return m_volatileP.find(_pc) != m_volatileP.end();
		}

		void create(TWord _pc, bool _execute);
		bool mayInterpret(TWord _pc) const;
		int m_compileBudget = -1;
		uint64_t m_interpreted = 0;
		void recreate(TWord _pc);

		void addLoop(const JitBlockInfo& _info);
		void addLoop(TWord _begin, TWord _end);
		void removeLoop(const JitBlockInfo& _info);
		void removeLoop(TWord _begin);

		void destroy(TWord _pc);
		void destroyToRecreate(TWord _pc);

		void checkModeChange() noexcept;
		void checkLoopEnd() noexcept;

		void onDebuggerAttached(DebuggerInterface& _debugger) const;

		void destroyAllBlocks();

		JitBlockEmitter* acquireEmitter(JitConfig&& _config);
		JitBlockEmitter* acquireEmitter(TWord _pc);
		void releaseEmitter(JitBlockEmitter* _emitter);

		JitBlockRuntimeData* acquireBlockRuntimeData();
		void releaseBlockRuntimeData(JitBlockRuntimeData* _b);

		void onFuncsResized(const JitBlockChain& _chain) const;

		JitTrampoline& getTrampoline() { return m_trampoline; }

	private:
		void checkPMemWrite() noexcept;
		void moveLoopEnd(TWord _begin, TWord _end);

		uint64_t m_staleCodeCount = 0;
		uint64_t m_blocksCreated = 0;
		DSP& m_dsp;
		JitTrampoline m_trampoline;

		asmjit::ASMJIT_ABI_NAMESPACE::JitRuntime* m_rt = nullptr;

		struct DspModeHash
		{
		    std::size_t operator () (const JitDspMode& m) const	{ return m.get(); }
		};

		std::unordered_map<JitDspMode, std::unique_ptr<JitBlockChain>, DspModeHash> m_chains;
		JitBlockChain* m_currentChain = nullptr;

		std::vector<TJitFunc> m_jitFuncs;
		std::set<TWord> m_volatileP;
		std::map<TWord, TWord> m_loops;
		std::set<TWord> m_loopEnds;

		std::unique_ptr<JitProfilingSupport> m_profiling;

		std::vector<JitBlockEmitter*> m_emitters;
		std::vector<JitBlockRuntimeData*> m_blockRuntimeDatas;

		JitConfig m_config;

		size_t m_maxUsedPAddress = 0;

		// the following data is accessed by JIT code at runtime, it NEEDS to be put last into this struct to be
		// able to use ARM relative addressing, see member ordering in dsp.h
		JitRuntimeData m_runtimeData;
	};
}
