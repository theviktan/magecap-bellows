#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace Bellows {

	// Writes a binary file's data in the order it's read back: values as they are in memory (little-endian
	// on every platform Bellows runs on), strings and arrays after their u32 length.
	class BinaryWriter
	{
	public:
		template<typename T>
		void Write(const T& value)
		{
			static_assert(std::is_trivially_copyable_v<T>, "Only plain values are written as their bytes");
			const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
			m_Bytes.insert(m_Bytes.end(), bytes, bytes + sizeof(T));
		}

		void WriteString(const std::string& text)
		{
			Write(static_cast<uint32_t>(text.size()));
			m_Bytes.insert(m_Bytes.end(), text.begin(), text.end());
		}

		template<typename T>
		void WriteArray(const std::vector<T>& values)
		{
			static_assert(std::is_trivially_copyable_v<T>, "Only arrays of plain values are written as their bytes");
			Write(static_cast<uint32_t>(values.size()));
			const auto* bytes = reinterpret_cast<const uint8_t*>(values.data());
			m_Bytes.insert(m_Bytes.end(), bytes, bytes + values.size() * sizeof(T));
		}

		const std::vector<uint8_t>& GetBytes() const { return m_Bytes; }
		std::vector<uint8_t> TakeBytes() { return std::move(m_Bytes); }
	private:
		std::vector<uint8_t> m_Bytes;
	};

	// Reads what a BinaryWriter wrote. Every read checks that the data holds it, and a string or array
	// longer than its limit is refused, so a damaged file can't read past its end or ask for a huge
	// allocation. After the first failed read every read fails, so a loader may check once at the end.
	class BinaryReader
	{
	public:
		explicit BinaryReader(std::span<const uint8_t> bytes) : m_Bytes(bytes) {}

		template<typename T>
		bool Read(T& value)
		{
			static_assert(std::is_trivially_copyable_v<T>, "Only plain values are read as their bytes");
			if (!Has(sizeof(T)))
				return false;
			std::memcpy(&value, m_Bytes.data() + m_Offset, sizeof(T));
			m_Offset += sizeof(T);
			return true;
		}

		bool ReadString(std::string& text, size_t maxLength)
		{
			uint32_t length = 0;
			if (!Read(length) || length > maxLength || !Has(length))
				return Fail();
			text.assign(reinterpret_cast<const char*>(m_Bytes.data() + m_Offset), length);
			m_Offset += length;
			return true;
		}

		template<typename T>
		bool ReadArray(std::vector<T>& values, size_t maxCount)
		{
			static_assert(std::is_trivially_copyable_v<T>, "Only arrays of plain values are read as their bytes");
			uint32_t count = 0;
			if (!Read(count) || count > maxCount || !Has(static_cast<size_t>(count) * sizeof(T)))
				return Fail();
			values.resize(count);
			if (count > 0)
				std::memcpy(values.data(), m_Bytes.data() + m_Offset, static_cast<size_t>(count) * sizeof(T));
			m_Offset += static_cast<size_t>(count) * sizeof(T);
			return true;
		}

		// A count read before the items it counts, refused past its limit.
		bool ReadCount(uint32_t& count, size_t maxCount)
		{
			return Read(count) && (count <= maxCount || Fail());
		}

		bool IsGood() const { return m_Good; }
		bool IsAtEnd() const { return m_Good && m_Offset == m_Bytes.size(); }
	private:
		bool Has(size_t size)
		{
			if (!m_Good || size > m_Bytes.size() - m_Offset)
				return Fail();
			return true;
		}
		bool Fail()
		{
			m_Good = false;
			return false;
		}
	private:
		std::span<const uint8_t> m_Bytes;
		size_t m_Offset = 0;
		bool m_Good = true;
	};

}
