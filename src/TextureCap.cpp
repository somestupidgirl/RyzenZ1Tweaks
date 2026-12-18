// Caps texture resolution when a texture is created on the GPU.
//
// A DDS file already holds every smaller copy of its image (the mip chain). For a texture larger
// than the cap, the hook creates the GPU texture from the first mip level that fits and leaves the
// larger levels out, so the file on disk is untouched and nothing is resized on the CPU.
//
// Only textures the game reads from are capped: shader-resource only, created with their pixel
// data, no CPU access, no render target/depth/UAV binding, not multisampled, no auto-generated mips.
// Shadow maps, the frame buffer and UI targets never match. If the smaller texture cannot be
// created, the original request goes through unchanged.
//
// The hook replaces CreateTexture2D in the device's vtable, so it needs no game addresses and
// chains to whatever was there before (Community Shaders, Display Tweaks).
#include "TextureCap.h"
#include "Settings.h"

#include <d3d11.h>

namespace TextureCap
{
	namespace
	{
		using CreateTexture2D_t = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*,
			const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**);

		using CreateShaderResourceView_t = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, ID3D11Resource*,
			const D3D11_SHADER_RESOURCE_VIEW_DESC*, ID3D11ShaderResourceView**);

		constexpr std::size_t kCreateTexture2DSlot = 5;  // IUnknown(3), CreateBuffer, CreateTexture1D
		constexpr std::size_t kCreateShaderResourceViewSlot = 7;  // CreateTexture2D, CreateTexture3D

		CreateShaderResourceView_t g_originalSRV{ nullptr };
		std::atomic<std::uint64_t> g_srvClamped{ 0 };

		CreateTexture2D_t          g_original{ nullptr };
		std::atomic<bool>          g_installed{ false };
		std::uint32_t              g_maxSize{ 2048 };
		std::atomic<std::uint64_t> g_seen{ 0 };
		std::atomic<std::uint64_t> g_capped{ 0 };
		std::atomic<std::uint64_t> g_failed{ 0 };
		std::atomic<std::uint64_t> g_bytesBefore{ 0 };
		std::atomic<std::uint64_t> g_bytesAfter{ 0 };
		std::atomic<bool>          g_loggedFirst{ false };

		bool IsBlockCompressed(DXGI_FORMAT a_format, std::uint32_t& a_blockBytes)
		{
			switch (a_format) {
			case DXGI_FORMAT_BC1_TYPELESS:
			case DXGI_FORMAT_BC1_UNORM:
			case DXGI_FORMAT_BC1_UNORM_SRGB:
			case DXGI_FORMAT_BC4_TYPELESS:
			case DXGI_FORMAT_BC4_UNORM:
			case DXGI_FORMAT_BC4_SNORM:
				a_blockBytes = 8;
				return true;
			case DXGI_FORMAT_BC2_TYPELESS:
			case DXGI_FORMAT_BC2_UNORM:
			case DXGI_FORMAT_BC2_UNORM_SRGB:
			case DXGI_FORMAT_BC3_TYPELESS:
			case DXGI_FORMAT_BC3_UNORM:
			case DXGI_FORMAT_BC3_UNORM_SRGB:
			case DXGI_FORMAT_BC5_TYPELESS:
			case DXGI_FORMAT_BC5_UNORM:
			case DXGI_FORMAT_BC5_SNORM:
			case DXGI_FORMAT_BC6H_TYPELESS:
			case DXGI_FORMAT_BC6H_UF16:
			case DXGI_FORMAT_BC6H_SF16:
			case DXGI_FORMAT_BC7_TYPELESS:
			case DXGI_FORMAT_BC7_UNORM:
			case DXGI_FORMAT_BC7_UNORM_SRGB:
				a_blockBytes = 16;
				return true;
			default:
				return false;
			}
		}

		// Bytes per pixel for the uncompressed formats Skyrim textures use; only feeds the statistics.
		std::uint32_t PixelBytes(DXGI_FORMAT a_format)
		{
			switch (a_format) {
			case DXGI_FORMAT_R8_UNORM:
			case DXGI_FORMAT_A8_UNORM:
				return 1;
			case DXGI_FORMAT_R8G8_UNORM:
			case DXGI_FORMAT_B5G6R5_UNORM:
			case DXGI_FORMAT_B5G5R5A1_UNORM:
			case DXGI_FORMAT_R16_UNORM:
			case DXGI_FORMAT_R16_FLOAT:
				return 2;
			case DXGI_FORMAT_R16G16B16A16_FLOAT:
			case DXGI_FORMAT_R16G16B16A16_UNORM:
				return 8;
			case DXGI_FORMAT_R32G32B32A32_FLOAT:
				return 16;
			default:
				return 4;
			}
		}

		std::uint64_t TextureBytes(const D3D11_TEXTURE2D_DESC& a_desc)
		{
			std::uint32_t blockBytes = 0;
			const bool    bc = IsBlockCompressed(a_desc.Format, blockBytes);
			const auto    pixelBytes = bc ? 0 : PixelBytes(a_desc.Format);
			std::uint64_t total = 0;
			for (UINT m = 0; m < a_desc.MipLevels; ++m) {
				const std::uint64_t w = std::max(1u, a_desc.Width >> m);
				const std::uint64_t h = std::max(1u, a_desc.Height >> m);
				total += bc ? ((w + 3) / 4) * ((h + 3) / 4) * blockBytes : w * h * pixelBytes;
			}
			return total * a_desc.ArraySize;
		}

		bool Eligible(const D3D11_TEXTURE2D_DESC& a_desc, const D3D11_SUBRESOURCE_DATA* a_init)
		{
			return a_init != nullptr &&
			       a_desc.MipLevels > 1 &&
			       std::max(a_desc.Width, a_desc.Height) > g_maxSize &&
			       a_desc.BindFlags == D3D11_BIND_SHADER_RESOURCE &&
			       a_desc.CPUAccessFlags == 0 &&
			       (a_desc.Usage == D3D11_USAGE_IMMUTABLE || a_desc.Usage == D3D11_USAGE_DEFAULT) &&
			       (a_desc.MiscFlags & ~D3D11_RESOURCE_MISC_TEXTURECUBE) == 0 &&
			       a_desc.SampleDesc.Count == 1;
		}

		// Number of top mip levels to leave out, or 0 if the texture should stay as it is.
		UINT LevelsToSkip(const D3D11_TEXTURE2D_DESC& a_desc)
		{
			std::uint32_t blockBytes = 0;
			const bool    bc = IsBlockCompressed(a_desc.Format, blockBytes);
			UINT          skip = 0;
			while (std::max(a_desc.Width >> skip, a_desc.Height >> skip) > g_maxSize && skip + 1 < a_desc.MipLevels) {
				++skip;
			}
			// Block-compressed textures need a top level whose sides are multiples of 4.
			while (skip > 0 && bc && (((a_desc.Width >> skip) % 4) != 0 || ((a_desc.Height >> skip) % 4) != 0)) {
				--skip;
			}
			return skip;
		}

		HRESULT STDMETHODCALLTYPE Hook_CreateTexture2D(ID3D11Device* a_device, const D3D11_TEXTURE2D_DESC* a_desc,
			const D3D11_SUBRESOURCE_DATA* a_init, ID3D11Texture2D** a_texture)
		{
			if (!a_desc || !a_texture || !Eligible(*a_desc, a_init)) {
				return g_original(a_device, a_desc, a_init, a_texture);
			}
			++g_seen;

			const UINT skip = LevelsToSkip(*a_desc);
			if (skip == 0) {
				return g_original(a_device, a_desc, a_init, a_texture);
			}

			D3D11_TEXTURE2D_DESC desc = *a_desc;
			desc.Width = std::max(1u, a_desc->Width >> skip);
			desc.Height = std::max(1u, a_desc->Height >> skip);
			desc.MipLevels = a_desc->MipLevels - skip;

			// Subresource i = mip + slice * mipLevels, for the old and the new chain alike.
			std::vector<D3D11_SUBRESOURCE_DATA> init(static_cast<std::size_t>(desc.ArraySize) * desc.MipLevels);
			for (UINT slice = 0; slice < desc.ArraySize; ++slice) {
				for (UINT mip = 0; mip < desc.MipLevels; ++mip) {
					init[slice * desc.MipLevels + mip] = a_init[slice * a_desc->MipLevels + mip + skip];
				}
			}

			const HRESULT hr = g_original(a_device, &desc, init.data(), a_texture);
			if (FAILED(hr)) {
				++g_failed;
				return g_original(a_device, a_desc, a_init, a_texture);
			}

			++g_capped;
			const auto before = TextureBytes(*a_desc);
			const auto after = TextureBytes(desc);
			g_bytesBefore += before;
			g_bytesAfter += after;
			if (!g_loggedFirst.exchange(true)) {
				logger::info("Textures: first cap {}x{} -> {}x{} (format {}, {} mips -> {})", a_desc->Width,
					a_desc->Height, desc.Width, desc.Height, static_cast<int>(desc.Format), a_desc->MipLevels,
					desc.MipLevels);
			}
			return hr;
		}
	}

	namespace
	{
		// The game's DDS loader asks for a view over the file's full mip count. A capped texture has
		// fewer levels, so that view is invalid and the whole texture load fails. Clamp the view's
		// level range to what the texture really has (any 2D texture; a no-op when it already fits).
		HRESULT STDMETHODCALLTYPE Hook_CreateShaderResourceView(ID3D11Device* a_device, ID3D11Resource* a_resource,
			const D3D11_SHADER_RESOURCE_VIEW_DESC* a_desc, ID3D11ShaderResourceView** a_view)
		{
			if (!a_desc || !a_resource) {
				return g_originalSRV(a_device, a_resource, a_desc, a_view);
			}
			D3D11_RESOURCE_DIMENSION dim{};
			a_resource->GetType(&dim);
			if (dim != D3D11_RESOURCE_DIMENSION_TEXTURE2D) {
				return g_originalSRV(a_device, a_resource, a_desc, a_view);
			}
			D3D11_TEXTURE2D_DESC tex{};
			static_cast<ID3D11Texture2D*>(a_resource)->GetDesc(&tex);

			D3D11_SHADER_RESOURCE_VIEW_DESC desc = *a_desc;
			UINT* mostDetailed = nullptr;
			UINT* levels = nullptr;
			switch (desc.ViewDimension) {
			case D3D11_SRV_DIMENSION_TEXTURE2D:
				mostDetailed = &desc.Texture2D.MostDetailedMip;
				levels = &desc.Texture2D.MipLevels;
				break;
			case D3D11_SRV_DIMENSION_TEXTURE2DARRAY:
				mostDetailed = &desc.Texture2DArray.MostDetailedMip;
				levels = &desc.Texture2DArray.MipLevels;
				break;
			case D3D11_SRV_DIMENSION_TEXTURECUBE:
				mostDetailed = &desc.TextureCube.MostDetailedMip;
				levels = &desc.TextureCube.MipLevels;
				break;
			case D3D11_SRV_DIMENSION_TEXTURECUBEARRAY:
				mostDetailed = &desc.TextureCubeArray.MostDetailedMip;
				levels = &desc.TextureCubeArray.MipLevels;
				break;
			default:
				return g_originalSRV(a_device, a_resource, a_desc, a_view);
			}
			if (*mostDetailed >= tex.MipLevels || *levels == static_cast<UINT>(-1) || *mostDetailed + *levels <= tex.MipLevels) {
				return g_originalSRV(a_device, a_resource, a_desc, a_view);
			}
			*levels = tex.MipLevels - *mostDetailed;
			++g_srvClamped;
			return g_originalSRV(a_device, a_resource, &desc, a_view);
		}
	}

	bool TryInstall()
	{
		if (g_installed) {
			return true;
		}
		const auto& cfg = Settings::Get().textures;
		if (!cfg.enabled) {
			return true;  // nothing to do; stop asking
		}
		auto* device = reinterpret_cast<ID3D11Device*>(RE::BSGraphics::Renderer::GetDevice());
		if (!device) {
			return false;
		}

		g_maxSize = static_cast<std::uint32_t>(cfg.maxSize);
		auto** vtable = *reinterpret_cast<void***>(device);
		void** slot = &vtable[kCreateTexture2DSlot];

		DWORD oldProtect = 0;
		if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
			logger::error("Textures: cannot unprotect the device vtable ({}), cap not installed", GetLastError());
			g_installed = true;
			return true;
		}
		g_original = reinterpret_cast<CreateTexture2D_t>(*slot);
		*slot = reinterpret_cast<void*>(&Hook_CreateTexture2D);
		VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
		FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void*));

		void** srvSlot = &vtable[kCreateShaderResourceViewSlot];
		if (VirtualProtect(srvSlot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
			g_originalSRV = reinterpret_cast<CreateShaderResourceView_t>(*srvSlot);
			*srvSlot = reinterpret_cast<void*>(&Hook_CreateShaderResourceView);
			VirtualProtect(srvSlot, sizeof(void*), oldProtect, &oldProtect);
			FlushInstructionCache(GetCurrentProcess(), srvSlot, sizeof(void*));
		} else {
			logger::error("Textures: cannot hook CreateShaderResourceView ({}); capped textures may fail to load", GetLastError());
		}

		g_installed = true;
		logger::info("Textures: cap at {} px installed on CreateTexture2D", g_maxSize);
		return true;
	}

	void LogSummary(const char* a_when)
	{
		if (!g_installed || !g_original) {
			return;
		}
		constexpr double MB = 1024.0 * 1024.0;
		const auto before = g_bytesBefore.load();
		const auto after = g_bytesAfter.load();
		// Totals since startup, including textures the game has unloaded again: an upper bound on
		// what is saved at any one moment, not the current saving.
		logger::info("Textures ({}): {} capped of {} over the cap ({} failed, {} views clamped); since startup {:.0f} MB uploaded "
		             "instead of {:.0f} MB ({:.0f} MB less)",
			a_when, g_capped.load(), g_seen.load(), g_failed.load(), g_srvClamped.load(), after / MB, before / MB, (before - after) / MB);
	}
}
