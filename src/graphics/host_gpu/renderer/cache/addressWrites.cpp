#include "graphics/host_gpu/renderer/cache/addressWrites.h"

#include "common/assert.h"
#include "common/logging/log.h"
#include "graphics/host_gpu/graphicContext.h"
#include "graphics/host_gpu/renderer/cache/bufferCache.h"
#include "graphics/host_gpu/renderer/cache/textureCache.h"
#include "graphics/host_gpu/renderer/commandScheduler.h"
#include "graphics/host_gpu/renderer/renderContext.h"
#include "graphics/host_gpu/vulkanCommon.h"

#include <algorithm>
#include <cstring>

namespace Libs::Graphics {

namespace {

constexpr uint64_t PageSize = BufferCache::CACHING_PAGESIZE;

void MemoryBarrier(CommandScheduler& scheduler, vk::PipelineStageFlags source,
                   vk::PipelineStageFlags destination) {
	scheduler.EndRendering();
	const vk::MemoryBarrier barrier {.srcAccessMask = vk::AccessFlagBits::eMemoryWrite,
	                                 .dstAccessMask = vk::AccessFlagBits::eMemoryRead |
	                                                  vk::AccessFlagBits::eMemoryWrite};
	scheduler.Current().Handle().pipelineBarrier(source, destination, vk::DependencyFlags {}, 1,
	                                             &barrier, 0, nullptr, 0, nullptr);
}

void BeforeTransfer(CommandScheduler& scheduler) {
	MemoryBarrier(scheduler, vk::PipelineStageFlagBits::eAllCommands,
	              vk::PipelineStageFlagBits::eTransfer);
}

void AfterTransfer(CommandScheduler& scheduler) {
	MemoryBarrier(scheduler, vk::PipelineStageFlagBits::eTransfer,
	              vk::PipelineStageFlagBits::eAllCommands | vk::PipelineStageFlagBits::eHost);
}

} // namespace

// Entries of 16 bytes, so the list starts on a multiple of four dwords.
constexpr uint32_t AddressWrites::STORES_DWORD =
    PAGES_DWORD + static_cast<uint32_t>(Common::AlignUp(BufferCache::CACHING_NUMPAGES / 32, 4));

AddressWrites::AddressWrites(GraphicContext& graphics, CommandScheduler& scheduler,
                             BufferCache& buffer_cache, TextureCache& texture_cache)
    : m_graphics(graphics), m_scheduler(scheduler), m_buffer_cache(buffer_cache),
      m_texture_cache(texture_cache) {}

AddressWrites::~AddressWrites() = default;

const Buffer* AddressWrites::GetBuffer() {
	if (!m_buffer) {
		const Common::FatalScope fatal;
		m_buffer = std::make_unique<Buffer>(
		    m_graphics, m_scheduler, MemoryUsage::DeviceLocal, 0, AllFlags,
		    STORES_DWORD * sizeof(uint32_t) + uint64_t {MAX_STORES} * sizeof(Store));
		SetVulkanObjectNameF(m_graphics.device, m_buffer->Handle(), "Address Write Buffer");
		m_buffer->Fill(0, STORES_DWORD * sizeof(uint32_t), 0);
	}
	return m_buffer.get();
}

void AddressWrites::Open(const RangeSet& pages) {
	pages.ForEach([this](uint64_t begin, uint64_t end) {
		// Contents only an image holds go to the buffer before the shader changes part of them.
		m_texture_cache.InvalidateMemoryFromGPU(begin, end - begin,
		                                        TextureCache::BufferWrite::Pages);
		(void)m_buffer_cache.ObtainBuffer(begin, end - begin, true);
	});
}

void AddressWrites::SetPages(const RangeSet& pages, bool open) {
	if (pages.Empty()) {
		return;
	}
	// Ranges can share a word of the page bits.
	std::map<uint64_t, uint32_t>               words;
	std::vector<std::pair<uint64_t, uint64_t>> runs;
	pages.ForEach([&](uint64_t begin, uint64_t end) {
		auto       page = BufferCache::PageIndex(begin);
		const auto last = page + (end - begin) / PageSize;
		while (page < last) {
			if (page % 32 == 0 && last - page >= 32) {
				const auto count = (last - page) / 32;
				runs.emplace_back(page / 32, count);
				page += count * 32;
				continue;
			}
			words[page / 32] |= 1u << (page % 32);
			page++;
		}
	});
	const auto offset = [](uint64_t word) { return (PAGES_DWORD + word) * sizeof(uint32_t); };
	const auto buffer = GetBuffer()->Handle();
	BeforeTransfer(m_scheduler);
	const auto command = m_scheduler.Current().Handle();
	for (const auto& [word, count]: runs) {
		command.fillBuffer(buffer, offset(word), count * sizeof(uint32_t), open ? ~0u : 0u);
	}
	for (const auto& [word, bits]: words) {
		command.fillBuffer(buffer, offset(word), sizeof(uint32_t), open ? bits : 0u);
	}
	AfterTransfer(m_scheduler);
}

void AddressWrites::Begin(uint64_t key, bool known_bases) {
	RunLateStores();
	if (m_active) {
		// The draw or dispatch that opened these was left out.
		SetPages(m_open, false);
	}
	if (m_shaders.size() >= MAX_SHADERS && !m_shaders.contains(key)) {
		m_shaders.clear();
	}
	auto& shader  = m_shaders[key];
	m_key         = key;
	m_wanted_runs = known_bases ? KNOWN_BASE_RUNS : UNKNOWN_BASE_RUNS;
	m_open        = {};
	m_active      = true;
	(void)GetBuffer();
	shader.pages.ForEach([this](uint64_t begin, uint64_t end) {
		m_scheduler.Context().ForEachMapped(begin, end - begin,
		                                    [this](uint64_t first, uint64_t last) {
			                                    // Whole pages only: a store next to the end of
			                                    // mapped memory stays on the list.
			                                    first = Common::AlignUp(first, PageSize);
			                                    last  = Common::AlignDown(last, PageSize);
			                                    if (first < last) {
				                                    m_open.Add(first, last - first);
			                                    }
		                                    });
	});
	Open(m_open);
	SetPages(m_open, true);
}

void AddressWrites::End() {
	if (!m_active) {
		return;
	}
	const Common::FatalScope fatal;
	m_active     = false;
	auto& shader = m_shaders[m_key];
	SetPages(std::exchange(m_open, {}), false);

	// Copies the head of the list, and the stores in it, to host memory.
	const auto read = [this](uint64_t offset, uint64_t size) {
		auto download = std::make_unique<Buffer>(m_graphics, m_scheduler, MemoryUsage::Download, 0,
		                                         vk::BufferUsageFlagBits::eTransferDst, size);
		BeforeTransfer(m_scheduler);
		const vk::BufferCopy copy {offset, 0, size};
		m_scheduler.Current().Handle().copyBuffer(m_buffer->Handle(), download->Handle(), 1, &copy);
		return download;
	};
	constexpr uint64_t first = PAGES_DWORD * sizeof(uint32_t);
	const auto         list  = STORES_DWORD * sizeof(uint32_t);
	const auto         clear = [this] {
        BeforeTransfer(m_scheduler);
        m_scheduler.Current().Handle().fillBuffer(m_buffer->Handle(), 0, first, 0);
        AfterTransfer(m_scheduler);
	};
	const auto take = [](Buffer& download, uint32_t count, std::vector<Store>& stores) {
		download.Invalidate(0, count * sizeof(Store));
		stores.resize(count);
		std::memcpy(stores.data(), download.Mapped().data(), count * sizeof(Store));
	};

	if (shader.clean_runs >= m_wanted_runs) {
		std::shared_ptr<Buffer> head   = read(0, first);
		std::shared_ptr<Buffer> stores = read(list, LATE_STORES * sizeof(Store));
		clear();
		m_scheduler.DeferOperation([this, head, stores, take, key = m_key] {
			head->Invalidate(0, sizeof(uint32_t));
			uint32_t count = 0;
			std::memcpy(&count, head->Mapped().data(), sizeof(count));
			if (count == 0) {
				return;
			}
			if (count > LATE_STORES) {
				LOGF("AddressWrites: %u of %u late stores were lost\n", count - LATE_STORES, count);
				m_close_all = true;
			}
			std::vector<Store> late;
			take(*stores, std::min(count, LATE_STORES), late);
			m_late.insert(m_late.end(), late.begin(), late.end());
			if (const auto it = m_shaders.find(key); it != m_shaders.end()) {
				it->second.clean_runs = 0;
			}
		});
		return;
	}

	const auto head = read(0, first);
	AfterTransfer(m_scheduler);
	m_scheduler.Finish();
	head->Invalidate(0, sizeof(uint32_t));
	uint32_t count = 0;
	std::memcpy(&count, head->Mapped().data(), sizeof(count));
	if (count == 0) {
		shader.clean_runs++;
		return;
	}
	if (count > MAX_STORES) {
		LOGF("AddressWrites: %u of %u stores were lost\n", count - MAX_STORES, count);
		count       = MAX_STORES;
		m_close_all = true;
	}
	const auto download = read(list, count * sizeof(Store));
	AfterTransfer(m_scheduler);
	clear();
	m_scheduler.Finish();
	std::vector<Store> stores;
	take(*download, count, stores);
	shader.clean_runs = 0;
	Carry(std::move(stores), &shader.pages);
}

void AddressWrites::RunLateStores() {
	if (!m_late.empty()) {
		Carry(std::exchange(m_late, {}), nullptr);
	}
	if (m_close_all && !m_active) {
		// Entries that say which pages atomics opened may be among the lost ones.
		const Common::FatalScope fatal;
		m_close_all = false;
		BeforeTransfer(m_scheduler);
		m_scheduler.Current().Handle().fillBuffer(
		    GetBuffer()->Handle(), PAGES_DWORD * sizeof(uint32_t),
		    (STORES_DWORD - PAGES_DWORD) * sizeof(uint32_t), 0);
		AfterTransfer(m_scheduler);
	}
}

void AddressWrites::Carry(std::vector<Store> stores, RangeSet* pages) {
	const Common::FatalScope fatal;
	// Stores of one invocation are in its order.
	std::map<uint64_t, std::pair<uint32_t, uint32_t>> dwords; // address -> mask, value
	RangeSet                                          touched;
	RangeSet                                          opened; // By atomics, in the shader.
	for (const auto& store: stores) {
		if (store.mask == 0) {
			opened.Add(Common::AlignDown(store.address, PageSize), PageSize);
		}
		if (!m_scheduler.Context().IsMapped(store.address, sizeof(uint32_t))) {
			continue;
		}
		if (store.mask == 0) {
			touched.Add(Common::AlignDown(store.address, PageSize), PageSize);
			continue;
		}
		auto& [mask, value] = dwords[store.address];
		mask |= store.mask;
		value = (value & ~store.mask) | (store.value & store.mask);
		touched.Add(Common::AlignDown(store.address, PageSize), PageSize);
	}
	SetPages(opened, false);
	if (touched.Empty()) {
		return;
	}
	RangeSet mapped;
	touched.ForEach([&](uint64_t begin, uint64_t end) {
		m_scheduler.Context().ForEachMapped(
		    begin, end - begin,
		    [&mapped](uint64_t first, uint64_t last) { mapped.Add(first, last - first); });
	});
	Open(mapped);
	if (pages != nullptr) {
		uint64_t count = 0;
		touched.ForEach([&](uint64_t begin, uint64_t end) { pages->Add(begin, end - begin); });
		pages->ForEach([&](uint64_t begin, uint64_t end) { count += (end - begin) / PageSize; });
		if (count > MAX_PAGES) {
			// Memory that keeps moving: start over instead of taking ever more of it.
			*pages = {};
		}
	}

	// One copy for every run of bytes.
	std::vector<uint8_t>                       bytes;
	std::vector<std::pair<uint64_t, uint64_t>> runs; // address, size
	for (const auto& [address, dword]: dwords) {
		for (uint32_t byte = 0; byte < sizeof(uint32_t); byte++) {
			if (((dword.first >> (byte * 8)) & 0xffu) == 0) {
				continue;
			}
			if (runs.empty() || runs.back().first + runs.back().second != address + byte) {
				runs.emplace_back(address + byte, 0);
			}
			runs.back().second++;
			bytes.push_back(static_cast<uint8_t>(dword.second >> (byte * 8)));
		}
	}
	m_buffer_cache.WriteRuns(runs, bytes);
}

} // namespace Libs::Graphics
