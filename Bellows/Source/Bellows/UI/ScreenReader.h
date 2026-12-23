#pragma once

#include "Bellows/UI/AccessTree.h"

#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;

namespace Bellows {

	// Lets screen readers (Narrator and NVDA on Windows, Orca on Linux) read and use a window's game UI,
	// through AccessKit: the system asks for the tree only once an assistive tool is reading the window,
	// so a game with no screen reader running pays nothing. The game hands it an AccessTree each frame
	// while IsActive, and does the actions the screen reader asks for (TakeActions).
	class ScreenReader
	{
	public:
		// On Windows it must be made before the window is first shown.
		ScreenReader(GLFWwindow* window, const std::string& windowName);
		~ScreenReader();

		ScreenReader(const ScreenReader&) = delete;
		ScreenReader& operator=(const ScreenReader&) = delete;

		// An assistive tool is reading the window.
		bool IsActive() const;
		// Sends the tree to the system when it differs from the last one sent. Bounds are window pixels.
		void Update(const AccessTree& tree);
		// The actions asked for since the last call, oldest first.
		std::vector<AccessAction> TakeActions();
		void SetWindowName(const std::string& name);
		// Linux needs telling when the window gains or loses focus (Windows tells AccessKit itself).
		void SetWindowFocused(bool focused);
		// Linux on X11 needs telling where the window is on the desktop, with and without its frame, after
		// it moves or changes size. Wayland doesn't say, and the bounds stay unset there; Windows needs none.
		void UpdateWindowBounds();

		// What AccessKit is given for 'tree', as its debug text (for tests).
		static std::string DescribeTree(const AccessTree& tree, const std::string& windowName);
	private:
		struct State;
		// What AccessKit's handlers hold instead of the state (ScreenReader.cpp says why).
		friend struct ScreenReaderLink;
		std::unique_ptr<State> m_State;
	};

}
