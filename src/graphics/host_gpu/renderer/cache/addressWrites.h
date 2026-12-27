#ifndef EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_CACHE_ADDRESSWRITES_H_
#define EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_CACHE_ADDRESSWRITES_H_

#include "common/abi.h"
#include "common/common.h"
#include "graphics/host_gpu/rangeSet.h"
#include "graphics/host_gpu/renderer/cache/streamBuffer.h"

#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

namespace Libs::Graphics {

struct GraphicContext;
class BufferCache;
class CommandScheduler;
class TextureCache;

// ArnaSX: stores through 64-bit addresses (FLAT and GLOBAL). No descriptor says where such a shader
// writes, so the caches cannot take the memory over before it runs. A store only goes to memory in
// pages opened for it. Any other store is put on a list, which is carried out after the draw or
// dispatch, and its pages are opened the next time the shader runs. An atomic operation needs the
// value it finds, so it opens the page itself and lists a store of no bits to say so.
class AddressWrites final {
public:
	// What a shader stores where: the bits of `mask` in the dword at `address`.
	struct Store {
		uint64_t address;
		uint32_t mask;
		uint32_t value;
	};
	static_assert(sizeof(Store) == 16);

	// The dwords of the buffer: the length of the list, then a bit for every open page, then the
	// list itself.
	static constexpr uint32_t PAGES_DWORD = 4;
	static const uint32_t     STORES_DWORD;
	static constexpr uint32_t MAX_STORES = 512 * 1024;

	AddressWrites(GraphicContext& graphics, CommandScheduler& scheduler, BufferCache& buffer_cache,
	              TextureCache& texture_cache);
	~AddressWrites();
	KYTY_CLASS_NO_COPY(AddressWrites);

	[[nodiscard]] const Buffer* GetBuffer();
	// Opens the pages the shaders behind `key` stored to before. The key covers the addresses the
	// stores start from where they are known. Call before the draw or dispatch binds its buffers,
	// which this can join.
	void Begin(uint64_t key, bool known_bases);
	// Closes the pages again and carries out the listed stores. Can wait for the GPU.
	void End();
	// Carries out stores found on a list that nobody waited for.
	void RunLateStores();

private:
	struct Shader {
		RangeSet pages;
		// The last runs that stored to open pages only. After enough of them the shader is trusted
		// to go on like that, and the GPU is not waited for.
		uint32_t clean_runs = 0;
	};

	void Open(const RangeSet& pages);
	void SetPages(const RangeSet& pages, bool open);
	void Carry(std::vector<Store> stores, RangeSet* pages);

	static constexpr uint32_t LATE_STORES       = 1023; // That fit in a copy of 16 KiB.
	static constexpr size_t   MAX_SHADERS       = 1024;
	static constexpr uint32_t KNOWN_BASE_RUNS   = 1;
	static constexpr uint32_t UNKNOWN_BASE_RUNS = 8;
	static constexpr uint64_t MAX_PAGES         = 16384; // 256 MiB for one shader.

	GraphicContext&                      m_graphics;
	CommandScheduler&                    m_scheduler;
	BufferCache&                         m_buffer_cache;
	TextureCache&                        m_texture_cache;
	std::unique_ptr<Buffer>              m_buffer;
	std::unordered_map<uint64_t, Shader> m_shaders;
	RangeSet                             m_open;
	uint64_t                             m_key         = 0;
	uint32_t                             m_wanted_runs = KNOWN_BASE_RUNS;
	bool                                 m_active      = false;
	bool                                 m_close_all   = false; // The list was too short once.
	std::vector<Store>                   m_late;
};

} // namespace Libs::Graphics

#endif // EMULATOR_SRC_GRAPHICS_HOST_GPU_RENDERER_CACHE_ADDRESSWRITES_H_
