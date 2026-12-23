#include "bwpch.h"
#include "Bellows/UI/ScreenReader.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#if defined(BW_PLATFORM_WINDOWS)
	#define GLFW_EXPOSE_NATIVE_WIN32
	#include <GLFW/glfw3native.h>
#endif
#include <accesskit.h>

#include <atomic>
#include <mutex>
#include <utility>

namespace Bellows {

	namespace {

		accesskit_role ToRole(const AccessNode& node)
		{
			switch (node.Role)
			{
				case AccessRole::Window:		return ACCESSKIT_ROLE_WINDOW;
				// An unnamed group is only a container, which screen readers pass through.
				case AccessRole::Group:			return node.Label.empty() ? ACCESSKIT_ROLE_GENERIC_CONTAINER : ACCESSKIT_ROLE_GROUP;
				case AccessRole::Dialog:		return ACCESSKIT_ROLE_DIALOG;
				case AccessRole::Label:			return ACCESSKIT_ROLE_LABEL;
				case AccessRole::Button:		return ACCESSKIT_ROLE_BUTTON;
				case AccessRole::CheckBox:		return ACCESSKIT_ROLE_CHECK_BOX;
				case AccessRole::Slider:		return ACCESSKIT_ROLE_SLIDER;
				case AccessRole::ComboBox:		return ACCESSKIT_ROLE_COMBO_BOX;
				case AccessRole::ListOption:	return ACCESSKIT_ROLE_LIST_BOX_OPTION;
				case AccessRole::TextInput:		return node.Multiline ? ACCESSKIT_ROLE_MULTILINE_TEXT_INPUT : ACCESSKIT_ROLE_TEXT_INPUT;
				case AccessRole::PasswordInput:	return ACCESSKIT_ROLE_PASSWORD_INPUT;
				case AccessRole::ScrollView:	return ACCESSKIT_ROLE_SCROLL_VIEW;
				case AccessRole::Image:			return ACCESSKIT_ROLE_IMAGE;
			}
			return ACCESSKIT_ROLE_GENERIC_CONTAINER;
		}

		accesskit_node* MakeNode(const AccessNode& source, const std::string& windowName)
		{
			accesskit_node* node = accesskit_node_new(ToRole(source));
			const std::string& label = source.Role == AccessRole::Window && source.Label.empty() ? windowName : source.Label;
			if (!label.empty())
				accesskit_node_set_label_with_length(node, label.data(), label.size());
			if (!source.Value.empty())
				accesskit_node_set_value_with_length(node, source.Value.data(), source.Value.size());
			if (!source.Description.empty())
				accesskit_node_set_description_with_length(node, source.Description.data(), source.Description.size());
			if (source.Bounds.Max.x > source.Bounds.Min.x && source.Bounds.Max.y > source.Bounds.Min.y)
			{
				accesskit_node_set_bounds(node, accesskit_rect { source.Bounds.Min.x, source.Bounds.Min.y,
					source.Bounds.Max.x, source.Bounds.Max.y });
			}
			if (source.Disabled)
				accesskit_node_set_disabled(node);
			else
			{
				if (source.Focusable)
					accesskit_node_add_action(node, ACCESSKIT_ACTION_FOCUS);
				switch (source.Role)
				{
					case AccessRole::Button:
					case AccessRole::CheckBox:
					case AccessRole::ListOption:
						accesskit_node_add_action(node, ACCESSKIT_ACTION_CLICK);
						break;
					case AccessRole::Slider:
						accesskit_node_add_action(node, ACCESSKIT_ACTION_INCREMENT);
						accesskit_node_add_action(node, ACCESSKIT_ACTION_DECREMENT);
						accesskit_node_add_action(node, ACCESSKIT_ACTION_SET_VALUE);
						break;
					case AccessRole::TextInput:
					case AccessRole::PasswordInput:
						accesskit_node_add_action(node, ACCESSKIT_ACTION_SET_VALUE);
						break;
					default:
						break;
				}
			}
			if (source.Toggled)
				accesskit_node_set_toggled(node, *source.Toggled ? ACCESSKIT_TOGGLED_TRUE : ACCESSKIT_TOGGLED_FALSE);
			if (source.Selected)
				accesskit_node_set_selected(node, *source.Selected);
			if (source.NumericValue)
			{
				accesskit_node_set_numeric_value(node, *source.NumericValue);
				accesskit_node_set_min_numeric_value(node, source.MinValue);
				accesskit_node_set_max_numeric_value(node, source.MaxValue);
				if (source.Step > 0.0)
					accesskit_node_set_numeric_value_step(node, source.Step);
			}
			if (source.Role == AccessRole::Dialog)
				accesskit_node_set_modal(node);
			if (source.Live)
				accesskit_node_set_live(node, ACCESSKIT_LIVE_POLITE);
			if (!source.Children.empty())
				accesskit_node_set_children(node, source.Children.size(), source.Children.data());
			return node;
		}

		accesskit_tree_update* MakeTreeUpdate(const AccessTree& tree, const std::string& windowName)
		{
			accesskit_tree_update* update = accesskit_tree_update_with_capacity_and_focus(tree.Nodes.size(), tree.Focus);
			accesskit_tree_info* info = accesskit_tree_info_new(AccessTree::c_AccessRootId);
			accesskit_tree_info_set_toolkit_name(info, "MageCap Bellows");
			accesskit_tree_info_set_toolkit_version(info, BW_VERSION);
			accesskit_tree_update_set_tree_info(update, info);
			for (const AccessNode& node : tree.Nodes)
				accesskit_tree_update_push_node(update, node.Id, MakeNode(node, windowName));
			return update;
		}

		AccessTree MakeEmptyTree()
		{
			AccessTree tree;
			AccessNode window;
			window.Id = AccessTree::c_AccessRootId;
			window.Role = AccessRole::Window;
			tree.Nodes.push_back(std::move(window));
			return tree;
		}

	}

	// What AccessKit's handlers are given. Freeing an adapter doesn't stop its handlers at once (on Linux
	// they run on AccessKit's own thread, and a call can still be on its way), so they can't be given the
	// state itself: they get a Link, which is never freed (one per window, a few bytes), and which the
	// screen reader cuts before its state goes. A handler holds the Link's lock while it uses the state.
	struct ScreenReaderLink
	{
		std::mutex Mutex;
		ScreenReader::State* Target = nullptr;
	};

	struct ScreenReader::State
	{
		GLFWwindow* Window = nullptr;
		// Read by AccessKit's handlers, which on Linux run on its own thread.
		std::mutex Mutex;
		AccessTree Tree = MakeEmptyTree();
		std::string WindowName;
		std::vector<AccessAction> Actions;
		std::atomic<bool> Active { false };
		std::atomic<bool> Resend { false };		// Activated since the last update: send the tree even if unchanged
		bool HasTree = false;
		ScreenReaderLink* Link = nullptr;		// Never freed: see ScreenReaderLink

#if defined(BW_PLATFORM_WINDOWS)
		accesskit_windows_subclassing_adapter* Adapter = nullptr;
#elif defined(BW_PLATFORM_LINUX)
		accesskit_unix_adapter* Adapter = nullptr;
#endif

		static accesskit_tree_update* OnActivate(void* userdata)
		{
			ScreenReaderLink& link = *static_cast<ScreenReaderLink*>(userdata);
			std::lock_guard linkLock(link.Mutex);
			if (!link.Target)
				return MakeTreeUpdate(MakeEmptyTree(), {});
			State& state = *link.Target;
			state.Active = true;
			state.Resend = true;
			std::lock_guard lock(state.Mutex);
			return MakeTreeUpdate(state.Tree, state.WindowName);
		}

		// Called by the update the main thread asks for, never after the link is cut.
		static accesskit_tree_update* OnUpdate(void* userdata)
		{
			State& state = *static_cast<State*>(userdata);
			std::lock_guard lock(state.Mutex);
			return MakeTreeUpdate(state.Tree, state.WindowName);
		}

		static void OnDeactivate(void* userdata)
		{
			ScreenReaderLink& link = *static_cast<ScreenReaderLink*>(userdata);
			std::lock_guard linkLock(link.Mutex);
			if (link.Target)
				link.Target->Active = false;
		}

		static void OnAction(accesskit_action_request* request, void* userdata)
		{
			AccessAction action;
			action.Target = request->target_node;
			bool known = true;
			switch (request->action)
			{
				case ACCESSKIT_ACTION_CLICK:		action.Kind = AccessActionKind::Click; break;
				case ACCESSKIT_ACTION_FOCUS:		action.Kind = AccessActionKind::Focus; break;
				case ACCESSKIT_ACTION_INCREMENT:	action.Kind = AccessActionKind::Increment; break;
				case ACCESSKIT_ACTION_DECREMENT:	action.Kind = AccessActionKind::Decrement; break;
				case ACCESSKIT_ACTION_SET_VALUE:
					if (request->data.has_value && request->data.value.tag == ACCESSKIT_ACTION_DATA_VALUE && request->data.value.value)
					{
						action.Kind = AccessActionKind::SetValue;
						action.Text = request->data.value.value;
					}
					else if (request->data.has_value && request->data.value.tag == ACCESSKIT_ACTION_DATA_NUMERIC_VALUE)
					{
						action.Kind = AccessActionKind::SetNumericValue;
						action.Number = request->data.value.numeric_value;
					}
					else
						known = false;
					break;
				default:
					known = false;
					break;
			}
			accesskit_action_request_free(request);
			if (!known)
				return;
			ScreenReaderLink& link = *static_cast<ScreenReaderLink*>(userdata);
			std::lock_guard linkLock(link.Mutex);
			if (!link.Target)
				return;
			std::lock_guard lock(link.Target->Mutex);
			// A stuck or flooding tool can't make the list grow without end.
			if (link.Target->Actions.size() < 256)
				link.Target->Actions.push_back(std::move(action));
		}
	};

	ScreenReader::ScreenReader(GLFWwindow* window, const std::string& windowName)
		: m_State(std::make_unique<State>())
	{
		m_State->Window = window;
		m_State->WindowName = windowName;
		m_State->Link = new ScreenReaderLink;
		m_State->Link->Target = m_State.get();
#if defined(BW_PLATFORM_WINDOWS)
		m_State->Adapter = accesskit_windows_subclassing_adapter_new(glfwGetWin32Window(window),
			&State::OnActivate, m_State->Link, &State::OnAction, m_State->Link);
#elif defined(BW_PLATFORM_LINUX)
		m_State->Adapter = accesskit_unix_adapter_new(&State::OnActivate, m_State->Link,
			&State::OnAction, m_State->Link, &State::OnDeactivate, m_State->Link);
		UpdateWindowBounds();
		// The window may already have focus, before its focus callback could say so.
		SetWindowFocused(glfwGetWindowAttrib(window, GLFW_FOCUSED) == GLFW_TRUE);
#endif
	}

	ScreenReader::~ScreenReader()
	{
		// Cut the link first: a handler that runs after this (or is running now, which this waits for) finds
		// no state. Then let go of the window.
		{
			std::lock_guard linkLock(m_State->Link->Mutex);
			m_State->Link->Target = nullptr;
		}
#if defined(BW_PLATFORM_WINDOWS)
		if (m_State->Adapter)
			accesskit_windows_subclassing_adapter_free(m_State->Adapter);
#elif defined(BW_PLATFORM_LINUX)
		if (m_State->Adapter)
			accesskit_unix_adapter_free(m_State->Adapter);
#endif
	}

	bool ScreenReader::IsActive() const
	{
		return m_State->Active;
	}

	void ScreenReader::Update(const AccessTree& tree)
	{
		State& state = *m_State;
		if (!state.Active)
			return;
		const bool resend = state.Resend.exchange(false);
		{
			std::lock_guard lock(state.Mutex);
			if (state.HasTree && !resend && state.Tree == tree)
				return;
			state.Tree = tree;
			state.HasTree = true;
		}
#if defined(BW_PLATFORM_WINDOWS)
		if (accesskit_windows_queued_events* events = accesskit_windows_subclassing_adapter_update_if_active(state.Adapter, &State::OnUpdate, &state))
			accesskit_windows_queued_events_raise(events);
#elif defined(BW_PLATFORM_LINUX)
		accesskit_unix_adapter_update_if_active(state.Adapter, &State::OnUpdate, &state);
#endif
	}

	std::vector<AccessAction> ScreenReader::TakeActions()
	{
		std::lock_guard lock(m_State->Mutex);
		return std::exchange(m_State->Actions, {});
	}

	void ScreenReader::SetWindowName(const std::string& name)
	{
		std::lock_guard lock(m_State->Mutex);
		if (m_State->WindowName == name)
			return;
		m_State->WindowName = name;
		m_State->Resend = true;
	}

	void ScreenReader::SetWindowFocused(bool focused)
	{
#if defined(BW_PLATFORM_LINUX)
		accesskit_unix_adapter_update_window_focus_state(m_State->Adapter, focused);
#else
		(void)focused;
#endif
	}

	void ScreenReader::UpdateWindowBounds()
	{
#if defined(BW_PLATFORM_LINUX)
		if (glfwGetPlatform() != GLFW_PLATFORM_X11)
			return;
		int x = 0, y = 0, width = 0, height = 0;
		int left = 0, top = 0, right = 0, bottom = 0;
		glfwGetWindowPos(m_State->Window, &x, &y);
		glfwGetFramebufferSize(m_State->Window, &width, &height);
		glfwGetWindowFrameSize(m_State->Window, &left, &top, &right, &bottom);
		const accesskit_rect outer { static_cast<double>(x - left), static_cast<double>(y - top),
			static_cast<double>(x + width + right), static_cast<double>(y + height + bottom) };
		const accesskit_rect inner { static_cast<double>(x), static_cast<double>(y),
			static_cast<double>(x + width), static_cast<double>(y + height) };
		accesskit_unix_adapter_set_root_window_bounds(m_State->Adapter, outer, inner);
#endif
	}

	std::string ScreenReader::DescribeTree(const AccessTree& tree, const std::string& windowName)
	{
		accesskit_tree_update* update = MakeTreeUpdate(tree, windowName);
		char* text = accesskit_tree_update_debug(update);
		std::string description = text ? text : "";
		accesskit_string_free(text);
		accesskit_tree_update_free(update);
		return description;
	}

}
