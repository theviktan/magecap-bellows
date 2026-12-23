#pragma once

#include "Bellows/Core/Events.h"
#include "Bellows/Core/KeyCodes.h"

#include <functional>
#include <memory>
#include <string>

struct GLFWwindow;

namespace Bellows {

	class ScreenReader;

	struct WindowSpecification
	{
		std::string Title = "MageCap Bellows";
		uint32_t Width = 1600;
		uint32_t Height = 900;
		bool Decorated = true;
		bool Fullscreen = false;
		bool Resizable = true;
		bool StartMaximized = false;
		std::string IconPath;	// Optional PNG used as the window/taskbar icon
		// Lets screen readers read and use the game's UI (UI/ScreenReader.h). On Windows the window then
		// opens hidden and shows once the screen reader is attached, as AccessKit needs.
		bool ScreenReader = false;
	};

	// A native OS window backed by GLFW. Rendering surfaces are created by the RenderDevice.
	class Window
	{
	public:
		using EventCallbackFn = std::function<void(Event&)>;

		explicit Window(const WindowSpecification& specification);
		~Window();

		Window(const Window&) = delete;
		Window& operator=(const Window&) = delete;

		// Processes window events and reads the first gamepad into Input.
		void PollEvents();

		uint32_t GetWidth() const { return m_Data.Width; }
		uint32_t GetHeight() const { return m_Data.Height; }
		uint32_t GetFramebufferWidth() const;
		uint32_t GetFramebufferHeight() const;
		float GetContentScale() const;
		bool IsMinimized() const;

		void SetTitle(const std::string& title);
		const std::string& GetTitle() const { return m_Data.Title; }
		void SetEventCallback(const EventCallbackFn& callback) { m_Data.EventCallback = callback; }
		void Maximize();
		void SetCursorLocked(bool locked);
		// Fullscreen on the monitor the window is mostly on, at its desktop resolution; back to a window
		// puts it where it was, at the size it had.
		bool IsFullscreen() const;
		void SetFullscreen(bool fullscreen);
		// The built-in shortcut games switch fullscreen with: Alt+Enter (either Enter) or F11, not a repeat.
		static bool IsFullscreenShortcut(KeyCode key, bool altDown, bool isRepeat);

		GLFWwindow* GetNativeWindow() const { return m_Window; }
		// The window's screen reader link; null unless the specification asked for one.
		ScreenReader* GetScreenReader() const { return m_ScreenReader.get(); }

		// GLFW must be initialized once per process before any window is created.
		static bool InitializeGLFW();
		static void ShutdownGLFW();
	private:
		void PollGamepad();
	private:
		struct WindowData
		{
			std::string Title;
			uint32_t Width = 0;
			uint32_t Height = 0;
			EventCallbackFn EventCallback;
			ScreenReader* Reader = nullptr;
		};

		GLFWwindow* m_Window = nullptr;
		std::unique_ptr<ScreenReader> m_ScreenReader;
		WindowData m_Data;
		int m_WindowedX = 0, m_WindowedY = 0, m_WindowedWidth = 0, m_WindowedHeight = 0;
	};

}
