#include "ForgeScript/Core/Pattern.h"

#include "ForgeScript/Core/Utf8.h"

#include <algorithm>
#include <set>

namespace ForgeScript::Pattern {

	namespace {

		bool IsAsciiLetter(unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
		bool IsDigit(unsigned char c) { return c >= '0' && c <= '9'; }

		// Any character past ASCII counts as a letter, so names like "café" or "Zoë" read as words without
		// a Unicode table. Its lead byte decides, and the whole character is taken.
		bool IsLetter(unsigned char lead) { return IsAsciiLetter(lead) || lead >= 0x80; }

		bool InClass(PieceKind kind, unsigned char lead)
		{
			switch (kind)
			{
				case PieceKind::Digits:  return IsDigit(lead);
				case PieceKind::Letters: return IsLetter(lead);
				case PieceKind::Word:    return IsLetter(lead) || IsDigit(lead) || lead == '_';
				case PieceKind::Space:   return lead == ' ' || lead == '\t';
				default:                 return false;
			}
		}

		size_t CharAt(std::string_view text, size_t at)
		{
			return std::min(Utf8::CharLength(static_cast<unsigned char>(text[at])), text.size() - at);
		}

		bool IsName(std::string_view name)
		{
			if (name.empty() || !(IsAsciiLetter(static_cast<unsigned char>(name[0])) || name[0] == '_'))
				return false;
			for (char c : name)
			{
				const unsigned char u = static_cast<unsigned char>(c);
				if (!IsAsciiLetter(u) && !IsDigit(u) && c != '_')
					return false;
			}
			return true;
		}

		std::string_view TrimSpaces(std::string_view text)
		{
			while (!text.empty() && text.front() == ' ')
				text.remove_prefix(1);
			while (!text.empty() && text.back() == ' ')
				text.remove_suffix(1);
			return text;
		}

		// "red, green or blue": commas and "or" both separate the choices.
		bool ReadChoices(std::string_view list, std::vector<std::string>& outChoices)
		{
			std::vector<std::string_view> byComma;
			size_t start = 0;
			for (size_t comma = list.find(','); ; comma = list.find(',', start))
			{
				byComma.push_back(list.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start));
				if (comma == std::string_view::npos)
					break;
				start = comma + 1;
			}
			for (std::string_view part : byComma)
			{
				// Pad with spaces so " or " also finds an "or" at either end, which leaves an empty choice.
				const std::string padded = " " + std::string(part) + " ";
				size_t from = 0;
				for (size_t at = padded.find(" or "); ; at = padded.find(" or ", from))
				{
					const std::string_view choice = TrimSpaces(std::string_view(padded).substr(from, at == std::string::npos ? std::string::npos : at - from));
					if (choice.empty())
						return false;
					outChoices.emplace_back(choice);
					if (at == std::string::npos)
						break;
					from = at + 3; // Keep the space after "or" for the next search.
				}
			}
			// The longest first, so "<one of sword or swordfish>" reads all of "swordfish".
			std::stable_sort(outChoices.begin(), outChoices.end(), [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
			return true;
		}

		bool ReadPiece(std::string_view inner, Piece& outPiece, std::string& outError)
		{
			const std::string written = "<" + std::string(inner) + ">";
			const size_t as = inner.rfind(" as ");
			if (as != std::string_view::npos)
			{
				const std::string_view name = inner.substr(as + 4);
				if (!IsName(name))
				{
					outError = "'" + std::string(name) + "' in " + written + " can't be a piece's name: a name starts with a letter or _ and holds only letters, digits and _.";
					return false;
				}
				outPiece.Name = std::string(name);
				inner = inner.substr(0, as);
			}

			static constexpr std::pair<std::string_view, PieceKind> c_Plain[] = {
				{ "number", PieceKind::Number }, { "whole number", PieceKind::WholeNumber }, { "digits", PieceKind::Digits },
				{ "word", PieceKind::Word }, { "letters", PieceKind::Letters }, { "space", PieceKind::Space }, { "any", PieceKind::Any },
			};
			for (const auto& [word, kind] : c_Plain)
			{
				if (inner == word)
				{
					outPiece.Kind = kind;
					return true;
				}
			}
			if (inner.substr(0, 7) == "one of ")
			{
				outPiece.Kind = PieceKind::OneOf;
				if (!ReadChoices(inner.substr(7), outPiece.Choices))
				{
					outError = written + " has an empty choice. Write it like <one of red, green or blue>.";
					return false;
				}
				return true;
			}
			if (inner.substr(0, 6) == "maybe " && inner.size() > 6)
			{
				outPiece.Kind = PieceKind::Maybe;
				outPiece.Text = std::string(inner.substr(6));
				return true;
			}
			if (inner == "maybe" || inner == "maybe ")
			{
				outError = written + " needs the text it may hold, like <maybe s>.";
				return false;
			}
			outError = "There's no piece " + written + " in the pattern. " + PieceList();
			return false;
		}

		// Where piece can end when it starts at 'at', the one to try first first.
		void Ends(const Piece& piece, std::string_view text, size_t at, std::vector<size_t>& outEnds)
		{
			outEnds.clear();
			const auto fitsAt = [&](const std::string& part) { return text.compare(at, part.size(), part) == 0; };
			switch (piece.Kind)
			{
				case PieceKind::Literal:
					if (fitsAt(piece.Text))
						outEnds.push_back(at + piece.Text.size());
					break;
				case PieceKind::Maybe:
					if (fitsAt(piece.Text))
						outEnds.push_back(at + piece.Text.size());
					outEnds.push_back(at);
					break;
				case PieceKind::OneOf:
					for (const std::string& choice : piece.Choices)
						if (fitsAt(choice))
							outEnds.push_back(at + choice.size());
					break;
				case PieceKind::Any:
					for (size_t end = at; ; end += CharAt(text, end))
					{
						outEnds.push_back(end);
						if (end >= text.size())
							break;
					}
					break;
				case PieceKind::Number:
				case PieceKind::WholeNumber:
				{
					size_t i = at;
					if (i < text.size() && (text[i] == '-' || text[i] == '+'))
						i++;
					while (i < text.size() && IsDigit(static_cast<unsigned char>(text[i])))
						outEnds.push_back(++i);
					if (piece.Kind == PieceKind::Number && !outEnds.empty() && i + 1 < text.size() && text[i] == '.' &&
						IsDigit(static_cast<unsigned char>(text[i + 1])))
					{
						i++;
						while (i < text.size() && IsDigit(static_cast<unsigned char>(text[i])))
							outEnds.push_back(++i);
					}
					std::reverse(outEnds.begin(), outEnds.end());
					break;
				}
				default:
					for (size_t end = at; end < text.size() && InClass(piece.Kind, static_cast<unsigned char>(text[end]));)
					{
						end += CharAt(text, end);
						outEnds.push_back(end);
					}
					std::reverse(outEnds.begin(), outEnds.end());
					break;
			}
		}

		// Tries every way the pieces can follow each other from 'start', with a stack of its own rather
		// than recursion, so a long text can't overflow the C++ stack. 'whole' asks for a fit up to the end
		// of text; otherwise the first fit of at least one character wins.
		Outcome Run(const Compiled& pattern, std::string_view text, size_t start, bool whole, Budget& budget, Fit& outFit)
		{
			const size_t count = pattern.Pieces.size();
			if (count == 0)
				return whole && start == text.size() ? Outcome::Fits : Outcome::NoFit;

			struct Frame
			{
				size_t Start;
				std::vector<size_t> Ends;
				size_t Next;
			};
			std::vector<Frame> frames;
			frames.reserve(count);
			frames.push_back({ start, {}, 0 });
			Ends(pattern.Pieces[0], text, start, frames.back().Ends);
			budget.Steps += frames.back().Ends.size();

			while (!frames.empty())
			{
				if (budget.Steps++ > budget.Limit)
					return Outcome::TooLong;
				Frame& frame = frames.back();
				if (frame.Next == frame.Ends.size())
				{
					frames.pop_back();
					continue;
				}
				const size_t end = frame.Ends[frame.Next++];
				if (frames.size() == count)
				{
					if (whole ? end == text.size() : end > start)
					{
						outFit.Start = start;
						outFit.End = end;
						outFit.Pieces.clear();
						for (const Frame& done : frames)
							outFit.Pieces.emplace_back(done.Start, done.Ends[done.Next - 1]);
						return Outcome::Fits;
					}
					continue;
				}
				// 'frame' isn't used past here: the push below can move the frames.
				frames.push_back({ end, {}, 0 });
				Ends(pattern.Pieces[frames.size() - 1], text, end, frames.back().Ends);
				budget.Steps += frames.back().Ends.size();
			}
			return Outcome::NoFit;
		}

	}

	const char* PieceList()
	{
		return "Pieces are <number>, <whole number>, <digits>, <word>, <letters>, <space>, <any>, <one of red, green or blue> "
			"and <maybe s>; write << for a plain <.";
	}

	bool Compile(std::string_view pattern, Compiled& outPattern, std::string& outError)
	{
		outPattern.Pieces.clear();
		std::string literal;
		const auto flush = [&]()
		{
			if (!literal.empty())
				outPattern.Pieces.push_back({ PieceKind::Literal, std::move(literal), {}, {} });
			literal.clear();
		};
		for (size_t i = 0; i < pattern.size(); i++)
		{
			if (pattern[i] != '<')
			{
				literal += pattern[i];
				continue;
			}
			if (i + 1 < pattern.size() && pattern[i + 1] == '<')
			{
				literal += '<';
				i++;
				continue;
			}
			const size_t close = pattern.find('>', i + 1);
			if (close == std::string_view::npos)
			{
				outError = "The pattern has a < with no > after it. Write << for a plain <.";
				return false;
			}
			Piece piece;
			if (!ReadPiece(pattern.substr(i + 1, close - i - 1), piece, outError))
				return false;
			flush();
			outPattern.Pieces.push_back(std::move(piece));
			i = close;
		}
		flush();

		std::set<std::string> names;
		for (const Piece& piece : outPattern.Pieces)
		{
			if (!piece.Name.empty() && !names.insert(piece.Name).second)
			{
				outError = "The pattern names two pieces '" + piece.Name + "'. Give each piece its own name.";
				return false;
			}
		}
		return true;
	}

	Outcome MatchWhole(const Compiled& pattern, std::string_view text, Budget& budget, Fit& outFit)
	{
		return Run(pattern, text, 0, true, budget, outFit);
	}

	Outcome Search(const Compiled& pattern, std::string_view text, size_t from, Budget& budget, Fit& outFit)
	{
		for (size_t at = from; at < text.size(); at += CharAt(text, at))
		{
			const Outcome outcome = Run(pattern, text, at, false, budget, outFit);
			if (outcome != Outcome::NoFit)
				return outcome;
		}
		return Outcome::NoFit;
	}

}
