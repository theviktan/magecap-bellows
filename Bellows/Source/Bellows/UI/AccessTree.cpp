#include "bwpch.h"
#include "Bellows/UI/AccessTree.h"

namespace Bellows {

	const char* AccessRoleToString(AccessRole role)
	{
		switch (role)
		{
			case AccessRole::Window:		return "window";
			case AccessRole::Group:			return "group";
			case AccessRole::Dialog:		return "dialog";
			case AccessRole::Label:			return "label";
			case AccessRole::Button:		return "button";
			case AccessRole::CheckBox:		return "check box";
			case AccessRole::Slider:		return "slider";
			case AccessRole::ComboBox:		return "combo box";
			case AccessRole::ListOption:	return "option";
			case AccessRole::TextInput:		return "text input";
			case AccessRole::PasswordInput:	return "password input";
			case AccessRole::ScrollView:	return "scroll view";
			case AccessRole::Image:			return "image";
		}
		return "group";
	}

	const AccessNode* AccessTree::Find(uint64_t id) const
	{
		for (const AccessNode& node : Nodes)
		{
			if (node.Id == id)
				return &node;
		}
		return nullptr;
	}

	uint64_t AccessTree::GetOptionId(uint64_t dropdown, size_t index)
	{
		// Spread by the golden ratio, so a dropdown's options and other entities' UUIDs don't meet.
		return dropdown ^ ((static_cast<uint64_t>(index) + 1) * 0x9E3779B97F4A7C15ull);
	}

}
