#include "ForgeScript/Tools/ScriptEvents.h"

#include "ForgeScript/Compiler/Lexer.h"

namespace ForgeScript {

	namespace {

		// An event's name starting at tokens[i], read as the compiler's EventName reads it: the text in
		// quotes, or the words up to 'with', 'by', 'then' or 'do'. Sets 'last' to its last token.
		std::string EventNameAt(const std::vector<Token>& tokens, size_t i, size_t& last)
		{
			if (i < tokens.size() && tokens[i].Type == TokenType::String)
			{
				last = i;
				return tokens[i].Text;
			}
			std::string name;
			for (; i < tokens.size() && tokens[i].IsWord() && tokens[i].Type != TokenType::With && tokens[i].Type != TokenType::By &&
				tokens[i].Type != TokenType::Then && tokens[i].Type != TokenType::Do; i++)
			{
				if (!name.empty())
					name += ' ';
				name += std::string(tokens[i].Lexeme);
				last = i;
			}
			return name;
		}

		// Whether the script sets 'name' from a worker: 'set name to start worker "..."' (the compiler's
		// StartsWorkerInto), which makes 'when name says ...' a worker's reply.
		bool StartsWorkerInto(const std::vector<Token>& tokens, std::string_view name)
		{
			for (size_t i = 0; i + 5 < tokens.size(); i++)
			{
				if (tokens[i].Type == TokenType::Set && tokens[i + 1].Type == TokenType::Identifier && tokens[i + 1].Lexeme == name &&
					tokens[i + 2].Type == TokenType::To && tokens[i + 3].Type == TokenType::Start &&
					tokens[i + 4].Type == TokenType::Identifier && tokens[i + 4].Lexeme == "worker" && tokens[i + 5].Type == TokenType::String)
				{
					return true;
				}
			}
			return false;
		}

		// Whether tokens[i] starts a line (or a one-line block's body), where 'tell' and 'reply' can start
		// a message.
		bool StartsStatement(const std::vector<Token>& tokens, size_t i)
		{
			if (i == 0)
				return true;
			const TokenType before = tokens[i - 1].Type;
			return before == TokenType::Newline || before == TokenType::Then || before == TokenType::Do || before == TokenType::Else ||
				before == TokenType::Otherwise;
		}

		bool IsEventWord(const Token& token)
		{
			return (token.IsWord() || token.Type == TokenType::String) && token.Type != TokenType::With;
		}

		// 'tell planner new day' or 'reply plans ready' starting at tokens[i], read as the compiler's IsTellAt
		// and IsReplyAt read them.
		bool IsMessageAt(const std::vector<Token>& tokens, size_t i)
		{
			const Token& word = tokens[i];
			if (word.Type != TokenType::Identifier || !StartsStatement(tokens, i))
				return false;
			if (word.Lexeme == "tell")
				return i + 2 < tokens.size() && tokens[i + 1].Type == TokenType::Identifier && IsEventWord(tokens[i + 2]);
			if (word.Lexeme == "reply")
				return i + 1 < tokens.size() && IsEventWord(tokens[i + 1]);
			return false;
		}

		// 'when "Start" is clicked' and 'wait for "Start" is clicked': the entity's name and 'is' come
		// before the event's own name.
		size_t AfterEntityName(const std::vector<Token>& tokens, size_t i)
		{
			if (i + 1 < tokens.size() && tokens[i].Type == TokenType::String && tokens[i + 1].Type == TokenType::Is)
				return i + 2;
			return i;
		}

	}

	ScriptEvents FindScriptEvents(const std::string& source)
	{
		ScriptEvents events;
		Lexer lexer(source);
		const std::vector<Token> tokens = lexer.Tokenize();
		for (size_t i = 0; i < tokens.size(); i++)
		{
			const Token& token = tokens[i];
			size_t last = 0;
			const bool isWhen = token.Type == TokenType::When && i + 1 < tokens.size() && tokens[i + 1].Type != TokenType::My;
			const bool isWait = token.Type == TokenType::Wait && i + 1 < tokens.size() && tokens[i + 1].Type == TokenType::For;
			if (isWhen || isWait)
			{
				size_t start = AfterEntityName(tokens, isWhen ? i + 1 : i + 2);
				// 'when planner says plans ready' listens for the worker's reply 'plans ready'.
				if (isWhen && start + 2 < tokens.size() && tokens[start].Type == TokenType::Identifier &&
					tokens[start + 1].Type == TokenType::Identifier && tokens[start + 1].Lexeme == "says" && StartsWorkerInto(tokens, tokens[start].Lexeme))
				{
					start += 2;
				}
				const std::string name = EventNameAt(tokens, start, last);
				if (name.empty())
					continue;
				events.Listened.insert(name);
				const Token& first = tokens[start];
				const Token& end = tokens[last];
				if (first.Line != end.Line)
					continue;
				EventListener listener;
				listener.Name = name;
				listener.Line = first.Line;
				listener.Column = first.Column;
				listener.EndColumn = end.Column + static_cast<int>(end.Lexeme.size());
				listener.Quoted = first.Type == TokenType::String;
				listener.IsWait = isWait;
				// The value names, as the compiler reads them: after 'with' or 'by', separated by commas or
				// 'and', on the same line.
				size_t j = last + 1;
				if (j < tokens.size() && (tokens[j].Type == TokenType::With || tokens[j].Type == TokenType::By) && tokens[j].Line == first.Line)
				{
					for (j++; j < tokens.size() && tokens[j].Line == first.Line && tokens[j].IsWord(); j++)
					{
						listener.ValueNames.push_back(std::string(tokens[j].Lexeme));
						listener.ValueColumns.push_back(tokens[j].Column);
						if (j + 1 < tokens.size() && (tokens[j + 1].Type == TokenType::Comma || tokens[j + 1].Type == TokenType::And))
							j++;
						else
							break;
					}
				}
				events.Listeners.push_back(std::move(listener));
			}
			else if (token.Type == TokenType::Start && i + 2 < tokens.size() && tokens[i + 1].Type == TokenType::Identifier &&
				tokens[i + 1].Lexeme == "worker" && tokens[i + 2].Type == TokenType::String)
			{
				events.Workers.push_back(tokens[i + 2].Text);
			}
			else if ((token.Type == TokenType::Trigger && i + 1 < tokens.size()) || IsMessageAt(tokens, i))
			{
				// 'tell planner new day' sends 'new day' to a worker; 'reply plans ready' sends 'plans ready'
				// back. Both are sent events, like a trigger's.
				const size_t at = token.Type == TokenType::Trigger ? i + 1 : token.Lexeme == "tell" ? i + 2 : i + 1;
				const std::string name = EventNameAt(tokens, at, last);
				const Token& first = tokens[at];
				const Token& end = tokens[last];
				if (!name.empty() && first.Line == end.Line)
				{
					EventTrigger trigger;
					trigger.Name = name;
					trigger.Line = first.Line;
					trigger.Column = first.Column;
					trigger.EndColumn = end.Column + static_cast<int>(end.Lexeme.size());
					trigger.Quoted = first.Type == TokenType::String;
					events.Triggers.push_back(std::move(trigger));
				}
			}
		}
		return events;
	}

	std::set<std::string> FindPythonTexts(const std::string& source)
	{
		// Plain '...' and "..." pieces of text, one line each; a backslash keeps the next character in
		// the text. Comments are skipped so a quote in one doesn't start a piece of text.
		std::set<std::string> texts;
		for (size_t i = 0; i < source.size(); i++)
		{
			const char c = source[i];
			if (c == '#')
			{
				while (i < source.size() && source[i] != '\n')
					i++;
				continue;
			}
			if (c != '"' && c != '\'')
				continue;
			std::string text;
			size_t j = i + 1;
			for (; j < source.size() && source[j] != c && source[j] != '\n'; j++)
			{
				if (source[j] == '\\' && j + 1 < source.size())
					j++;
				text += source[j];
			}
			if (j < source.size() && source[j] == c)
				texts.insert(std::move(text));
			i = j;
		}
		return texts;
	}

}
