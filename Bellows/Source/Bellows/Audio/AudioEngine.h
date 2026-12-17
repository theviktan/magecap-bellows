#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Audio/AudioMixer.h"
#include "Bellows/Core/UUID.h"

#include <glm/glm.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct ma_engine;
struct ma_sound;
typedef struct ma_sound ma_sound_group;

namespace Bellows {

	class Scene;
	class Entity;

	// Process-wide audio output (miniaudio). Falls back to a silent null device when no audio
	// hardware is available, so headless servers and CI behave like a normal machine.
	class AudioEngine
	{
	public:
		static bool Init(bool forceNullDevice = false);
		static void Shutdown();
		static bool IsInitialized();
		static bool IsNullDevice();

		static ma_engine* GetEngine();

		static void SetMasterVolume(float volume);
		static float GetMasterVolume();

		// Buses group sounds like a mixer: "Master" (everything), "Music" and "Effects", and the buses the
		// project adds, each feeding Master or another bus through its chain of effects. Unknown names are
		// rejected (false / 0).
		static const std::vector<std::string>& GetBusNames();
		static bool IsBus(const std::string& bus);
		static bool SetBusVolume(const std::string& bus, float volume);
		static float GetBusVolume(const std::string& bus);
		// Muting keeps the volume, so unmuting restores it.
		static bool SetBusMuted(const std::string& bus, bool muted);
		static bool IsBusMuted(const std::string& bus);
		// The miniaudio group sounds of a bus are created in; null when the engine isn't running.
		static ma_sound_group* GetBusGroup(const std::string& bus);

		// The mixer: set whole from the project (each play starts from it), and changed piece by piece by
		// scripts and the editor. Works without an audio device; the sound follows once there is one.
		static void ApplyMixer(const AudioMixerConfig& mixer);
		static const AudioMixerConfig& GetMixer();
		// A new effect at the end of a bus's chain, with its default settings: its index, or nothing for an
		// unknown bus or a full chain.
		static std::optional<size_t> AddBusEffect(const std::string& bus, AudioEffectType type);
		static bool RemoveBusEffect(const std::string& bus, size_t index);
		// Kept in the setting's range; false for an unknown bus, index or setting. A playing reverb or delay
		// keeps its tail through the change.
		static bool SetBusEffectValue(const std::string& bus, size_t index, const std::string& setting, float value);
		static bool SetBusEffectEnabled(const std::string& bus, size_t index, bool enabled);

		// Fire-and-forget 2D sound (UI clicks, pickups). Path is absolute or project-relative.
		static bool PlayOneShot(const std::string& path, float volume = 1.0f, const std::string& bus = "Effects");
		// Fire-and-forget 3D sound at a world position (impacts, landings), quieter with distance from the
		// listener past 'minDistance' meters and silent past 'maxDistance'. 'pitch' 1 is as recorded.
		static bool PlayOneShotAt(const std::string& path, const glm::vec3& position, float volume = 1.0f, float pitch = 1.0f,
			float minDistance = 1.0f, float maxDistance = 50.0f, const std::string& bus = "Effects");
		// How many one-shots have started since the engine started, with the path of the last (for tests
		// and diagnostics).
		static uint64_t GetOneShotCount();
		static const std::string& GetLastOneShot();

		static void SetListener(const glm::vec3& position, const glm::vec3& forward, const glm::vec3& up);
	};

	// Sounds owned by the AudioSource components of one running scene.
	class SceneAudio
	{
	public:
		explicit SceneAudio(Scene& scene);
		~SceneAudio();

		SceneAudio(const SceneAudio&) = delete;
		SceneAudio& operator=(const SceneAudio&) = delete;

		void OnRuntimeStart();
		// Starts the Play On Start sources among entities that arrived with a new scene (Scene::ChangeScene).
		void OnEntitiesLoaded(const std::vector<Entity>& entities);
		// Creates sounds for new sources, follows entity positions and the active listener.
		void OnUpdate();
		void OnEntityDestroyed(Entity entity);

		bool Play(Entity entity);
		void Stop(Entity entity);
		void Pause(Entity entity);
		bool IsPlaying(Entity entity) const;
		// Applies volume/pitch/loop/distance settings from the component to a live sound.
		void ApplySettings(Entity entity);

		size_t GetSoundCount() const { return m_Sounds.size(); }
	private:
		ma_sound* GetOrCreateSound(Entity entity);
	private:
		Scene& m_Scene;
		std::unordered_map<UUID, ma_sound*> m_Sounds;
		std::unordered_map<UUID, std::string> m_SoundKeys;	// Clip and bus a sound was made with
	};

}
