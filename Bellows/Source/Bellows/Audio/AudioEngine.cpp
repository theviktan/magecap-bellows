#include "bwpch.h"
#include "Bellows/Audio/AudioEngine.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Audio/AudioFiles.h"
#include "Bellows/Audio/AudioEffects.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <miniaudio.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace Bellows {

	namespace {

		// One effect in a bus's chain: a miniaudio node running an AudioEffectProcessor. Settings changed
		// from the main thread wait in Pending until the audio thread's next block picks them up.
		struct EffectNode
		{
			ma_node_base Base {};		// First, so the node's address is this one's
			std::unique_ptr<AudioEffectProcessor> Processor;
			uint32_t Channels = 2;
			bool Enabled = true;
			std::mutex PendingLock;
			AudioEffectConfig Pending;
			std::atomic<bool> Changed { false };
			bool Ready = false;
		};

		void ProcessEffect(ma_node* node, const float** framesIn, ma_uint32* frameCountIn, float** framesOut, ma_uint32* frameCountOut)
		{
			EffectNode& effect = *reinterpret_cast<EffectNode*>(node);
			const ma_uint32 frames = frameCountIn && framesIn && framesIn[0] ? std::min(*frameCountIn, *frameCountOut) : *frameCountOut;
			*frameCountOut = frames;
			float* out = framesOut[0];
			if (framesIn && framesIn[0])
				std::copy_n(framesIn[0], static_cast<size_t>(frames) * effect.Channels, out);
			else
				std::fill_n(out, static_cast<size_t>(frames) * effect.Channels, 0.0f);
			// A change waits a block rather than holding up the audio thread.
			if (effect.Changed.load(std::memory_order_acquire) && effect.PendingLock.try_lock())
			{
				effect.Processor->Configure(effect.Pending);
				effect.Enabled = effect.Pending.Enabled;
				effect.Changed.store(false, std::memory_order_release);
				effect.PendingLock.unlock();
			}
			if (effect.Enabled)
				effect.Processor->Process(out, frames);
		}

		// Processed even while nothing plays into it, so a reverb's or delay's tail rings out.
		ma_node_vtable s_EffectVTable = { ProcessEffect, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING | MA_NODE_FLAG_ALLOW_NULL_INPUT };

		struct Bus
		{
			std::string Name;
			ma_sound_group Group {};
			bool GroupReady = false;		// False if the group failed to start: its sounds go straight to the speakers
			float Volume = 1.0f;
			bool Muted = false;
			std::vector<std::unique_ptr<EffectNode>> Effects;
		};

		struct AudioState
		{
			ma_engine Engine {};
			AudioFiles Files;
			bool Initialized = false;
			bool NullDevice = false;
			std::vector<ma_sound*> OneShots;	// Fire-and-forget sounds, released once finished
			uint64_t OneShotCount = 0;
			std::string LastOneShot;
			// The mixer as set (by the project and by scripts), and its buses' miniaudio nodes. A bus keeps its
			// address while it exists: sounds hold its group.
			AudioMixerConfig Mixer;
			std::vector<std::string> BusNames = Mixer.GetNames();
			std::vector<std::unique_ptr<Bus>> Buses;
		};


		AudioState s_Audio;

		void ReleaseOneShots(bool releaseAll)
		{
			std::erase_if(s_Audio.OneShots, [releaseAll](ma_sound* sound)
			{
				if (!releaseAll && !ma_sound_at_end(sound))
					return false;
				ma_sound_uninit(sound);
				delete sound;
				return true;
			});
		}

		std::filesystem::path ResolveAudioPath(const std::string& path)
		{
			return AssetManager::GetAbsolutePath(path);
		}

		Bus* FindBus(const std::string& name)
		{
			for (const std::unique_ptr<Bus>& bus : s_Audio.Buses)
			{
				if (bus->Name == name)
					return bus.get();
			}
			return nullptr;
		}

		void ApplyBusVolume(Bus& bus)
		{
			if (s_Audio.Initialized && bus.GroupReady)
				ma_sound_group_set_volume(&bus.Group, bus.Muted ? 0.0f : bus.Volume);
		}

		void ReleaseEffects(Bus& bus)
		{
			// Uninitializing a node detaches it and waits for the audio thread to be done with it.
			for (const std::unique_ptr<EffectNode>& effect : bus.Effects)
			{
				if (effect->Ready)
					ma_node_uninit(&effect->Base, nullptr);
			}
			bus.Effects.clear();
		}

		void ReleaseBus(Bus& bus)
		{
			ReleaseEffects(bus);
			if (bus.GroupReady)
				ma_sound_group_uninit(&bus.Group);
			bus.GroupReady = false;
		}

		// The bus's group, through its effects, into the bus it feeds (Master: the speakers).
		void WireBus(Bus& bus, const AudioBusConfig& config)
		{
			if (!bus.GroupReady)
				return;
			ReleaseEffects(bus);
			const uint32_t channels = ma_engine_get_channels(&s_Audio.Engine);
			const uint32_t sampleRate = ma_engine_get_sample_rate(&s_Audio.Engine);
			ma_node_graph* graph = ma_engine_get_node_graph(&s_Audio.Engine);
			for (const AudioEffectConfig& settings : config.Effects)
			{
				auto effect = std::make_unique<EffectNode>();
				effect->Channels = channels;
				effect->Processor = AudioEffectProcessor::Create(settings.Type, channels, sampleRate);
				effect->Processor->Configure(settings);
				effect->Enabled = settings.Enabled;
				ma_node_config nodeConfig = ma_node_config_init();
				nodeConfig.vtable = &s_EffectVTable;
				nodeConfig.pInputChannels = &channels;
				nodeConfig.pOutputChannels = &channels;
				effect->Ready = ma_node_init(graph, &nodeConfig, nullptr, &effect->Base) == MA_SUCCESS;
				if (!effect->Ready)
				{
					BW_CORE_ERROR("Audio: could not start the '{}' bus's {}; it's left out", bus.Name, AudioEffects::GetLabel(settings.Type));
					continue;
				}
				bus.Effects.push_back(std::move(effect));
			}

			Bus* output = config.Output.empty() ? nullptr : FindBus(config.Output);
			ma_node* target = output && output->GroupReady ? static_cast<ma_node*>(&output->Group) : ma_engine_get_endpoint(&s_Audio.Engine);
			ma_node* from = &bus.Group;
			for (const std::unique_ptr<EffectNode>& effect : bus.Effects)
			{
				ma_node_attach_output_bus(from, 0, &effect->Base, 0);
				from = &effect->Base;
			}
			ma_node_attach_output_bus(from, 0, target, 0);
		}

		// The buses' nodes made to match the mixer: groups for new buses, none for removed ones, and every
		// bus's chain made again.
		void BuildMixer()
		{
			if (!s_Audio.Initialized)
				return;
			std::erase_if(s_Audio.Buses, [](std::unique_ptr<Bus>& bus)
			{
				if (s_Audio.Mixer.Find(bus->Name))
					return false;
				ReleaseBus(*bus);
				return true;
			});
			for (const AudioBusConfig& config : s_Audio.Mixer.Buses)
			{
				if (FindBus(config.Name))
					continue;
				auto bus = std::make_unique<Bus>();
				bus->Name = config.Name;
				bus->GroupReady = ma_sound_group_init(&s_Audio.Engine, 0, nullptr, &bus->Group) == MA_SUCCESS;
				if (!bus->GroupReady)
					BW_CORE_ERROR("Audio: could not create the '{}' bus; its sounds play straight to the speakers", config.Name);
				s_Audio.Buses.push_back(std::move(bus));
			}
			for (const AudioBusConfig& config : s_Audio.Mixer.Buses)
			{
				Bus& bus = *FindBus(config.Name);
				bus.Volume = config.Volume;
				bus.Muted = false;
				ApplyBusVolume(bus);
				WireBus(bus, config);
			}
		}

		// The live effect at 'index' of a bus, after its settings in the mixer changed.
		void UpdateEffect(const std::string& busName, size_t index)
		{
			Bus* bus = FindBus(busName);
			const AudioBusConfig* config = s_Audio.Mixer.Find(busName);
			if (!bus || !config || index >= bus->Effects.size() || index >= config->Effects.size())
				return;
			EffectNode& effect = *bus->Effects[index];
			std::lock_guard lock(effect.PendingLock);
			effect.Pending = config->Effects[index];
			effect.Changed.store(true, std::memory_order_release);
		}

		void RewireBus(const std::string& busName)
		{
			Bus* bus = FindBus(busName);
			const AudioBusConfig* config = s_Audio.Mixer.Find(busName);
			if (s_Audio.Initialized && bus && config)
				WireBus(*bus, *config);
		}

	}

	bool AudioEngine::Init(bool forceNullDevice)
	{
		if (s_Audio.Initialized)
			return true;

		// Sounds are opened through AudioFiles, so a packed game's come from its pack.
		if (!s_Audio.Files.Init())
		{
			BW_CORE_ERROR("Failed to initialize the audio engine's file access");
			return false;
		}
		ma_vfs* files = reinterpret_cast<ma_vfs*>(&s_Audio.Files);
		ma_engine_config config = ma_engine_config_init();
		config.pResourceManagerVFS = files;
		if (!forceNullDevice && ma_engine_init(&config, &s_Audio.Engine) == MA_SUCCESS)
		{
			s_Audio.Initialized = true;
			s_Audio.NullDevice = false;
			BuildMixer();
			BW_CORE_INFO("Audio engine ready ({} Hz)", ma_engine_get_sample_rate(&s_Audio.Engine));
			return true;
		}

		// No usable device: run the full mixer without output so behaviour stays identical.
		config = ma_engine_config_init();
		config.pResourceManagerVFS = files;
		config.noDevice = MA_TRUE;
		config.channels = 2;
		config.sampleRate = 48000;
		if (ma_engine_init(&config, &s_Audio.Engine) != MA_SUCCESS)
		{
			BW_CORE_ERROR("Failed to initialize the audio engine");
			return false;
		}
		s_Audio.Initialized = true;
		s_Audio.NullDevice = true;
		BuildMixer();
		BW_CORE_INFO("Audio engine ready (no output device, sound is silent)");
		return true;
	}

	void AudioEngine::Shutdown()
	{
		if (!s_Audio.Initialized)
			return;
		ReleaseOneShots(true);
		for (const std::unique_ptr<Bus>& bus : s_Audio.Buses)
			ReleaseBus(*bus);
		s_Audio.Buses.clear();
		ma_engine_uninit(&s_Audio.Engine);
		s_Audio.Initialized = false;
	}

	bool AudioEngine::IsInitialized()
	{
		return s_Audio.Initialized;
	}

	bool AudioEngine::IsNullDevice()
	{
		return s_Audio.NullDevice;
	}

	ma_engine* AudioEngine::GetEngine()
	{
		return s_Audio.Initialized ? &s_Audio.Engine : nullptr;
	}

	void AudioEngine::SetMasterVolume(float volume)
	{
		SetBusVolume("Master", volume);
	}


	float AudioEngine::GetMasterVolume()
	{
		return s_Audio.Initialized ? GetBusVolume("Master") : 0.0f;
	}

	const std::vector<std::string>& AudioEngine::GetBusNames()
	{
		return s_Audio.BusNames;
	}

	bool AudioEngine::IsBus(const std::string& bus)
	{
		return s_Audio.Mixer.Find(bus) != nullptr;
	}

	bool AudioEngine::SetBusVolume(const std::string& name, float volume)
	{
		AudioBusConfig* config = s_Audio.Mixer.Find(name);
		if (!config)
			return false;
		config->Volume = std::isfinite(volume) ? std::clamp(volume, 0.0f, 4.0f) : 1.0f;
		if (Bus* bus = FindBus(name))
		{
			bus->Volume = config->Volume;
			ApplyBusVolume(*bus);
		}
		return true;
	}

	float AudioEngine::GetBusVolume(const std::string& name)
	{
		const AudioBusConfig* config = s_Audio.Mixer.Find(name);
		return config ? config->Volume : 0.0f;
	}

	bool AudioEngine::SetBusMuted(const std::string& name, bool muted)
	{
		if (!IsBus(name))
			return false;
		Bus* bus = FindBus(name);
		if (!bus)
			return true;
		bus->Muted = muted;
		ApplyBusVolume(*bus);
		return true;
	}

	bool AudioEngine::IsBusMuted(const std::string& name)
	{
		const Bus* bus = FindBus(name);
		return bus && bus->Muted;
	}

	ma_sound_group* AudioEngine::GetBusGroup(const std::string& name)
	{
		Bus* bus = FindBus(name);
		return s_Audio.Initialized && bus && bus->GroupReady ? &bus->Group : nullptr;
	}

	void AudioEngine::ApplyMixer(const AudioMixerConfig& mixer)
	{
		s_Audio.Mixer = mixer;
		s_Audio.Mixer.Normalize();
		s_Audio.BusNames = s_Audio.Mixer.GetNames();
		BuildMixer();
	}

	const AudioMixerConfig& AudioEngine::GetMixer()
	{
		return s_Audio.Mixer;
	}

	std::optional<size_t> AudioEngine::AddBusEffect(const std::string& busName, AudioEffectType type)
	{
		AudioBusConfig* bus = s_Audio.Mixer.Find(busName);
		if (!bus || bus->Effects.size() >= AudioMixerConfig::MaxEffects)
			return std::nullopt;
		bus->Effects.push_back(AudioEffectConfig::Make(type));
		RewireBus(busName);
		return bus->Effects.size() - 1;
	}

	bool AudioEngine::RemoveBusEffect(const std::string& busName, size_t index)
	{
		AudioBusConfig* bus = s_Audio.Mixer.Find(busName);
		if (!bus || index >= bus->Effects.size())
			return false;
		bus->Effects.erase(bus->Effects.begin() + static_cast<std::ptrdiff_t>(index));
		RewireBus(busName);
		return true;
	}

	bool AudioEngine::SetBusEffectValue(const std::string& busName, size_t index, const std::string& setting, float value)
	{
		AudioBusConfig* bus = s_Audio.Mixer.Find(busName);
		if (!bus || index >= bus->Effects.size() || !bus->Effects[index].Set(setting, value))
			return false;
		UpdateEffect(busName, index);
		return true;
	}

	bool AudioEngine::SetBusEffectEnabled(const std::string& busName, size_t index, bool enabled)
	{
		AudioBusConfig* bus = s_Audio.Mixer.Find(busName);
		if (!bus || index >= bus->Effects.size())
			return false;
		bus->Effects[index].Enabled = enabled;
		UpdateEffect(busName, index);
		return true;
	}

	uint64_t AudioEngine::GetOneShotCount()
	{
		return s_Audio.OneShotCount;
	}

	const std::string& AudioEngine::GetLastOneShot()
	{
		return s_Audio.LastOneShot;
	}

	namespace {

		// A one-shot sound loaded on a bus and ready to start; null (with the reason logged) when it can't be.
		ma_sound* LoadOneShot(const std::string& path, const std::string& bus, bool spatial)
		{
			if (!AudioEngine::IsBus(bus))
			{
				BW_CORE_ERROR("Audio: unknown bus '{}'", bus);
				return nullptr;
			}
			const std::filesystem::path absolutePath = ResolveAudioPath(path);
			auto* sound = new ma_sound();
			const ma_uint32 flags = MA_SOUND_FLAG_DECODE | (spatial ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION);
			if (ma_sound_init_from_file(&s_Audio.Engine, absolutePath.string().c_str(), flags, AudioEngine::GetBusGroup(bus), nullptr, sound) != MA_SUCCESS)
			{
				delete sound;
				BW_CORE_ERROR("Audio: could not load '{}'", path);
				return nullptr;
			}
			return sound;
		}

	}

	bool AudioEngine::PlayOneShotAt(const std::string& path, const glm::vec3& position, float volume, float pitch,
		float minDistance, float maxDistance, const std::string& bus)
	{
		if (!s_Audio.Initialized)
			return false;
		ma_sound* sound = LoadOneShot(path, bus, true);
		if (!sound)
			return false;
		ma_sound_set_position(sound, position.x, position.y, position.z);
		ma_sound_set_attenuation_model(sound, ma_attenuation_model_inverse);
		minDistance = std::isfinite(minDistance) ? std::max(minDistance, 0.01f) : 1.0f;
		ma_sound_set_min_distance(sound, minDistance);
		ma_sound_set_max_distance(sound, std::isfinite(maxDistance) ? std::max(maxDistance, minDistance) : 50.0f);
		ma_sound_set_volume(sound, std::isfinite(volume) ? std::max(volume, 0.0f) : 1.0f);
		ma_sound_set_pitch(sound, std::isfinite(pitch) ? std::clamp(pitch, 0.1f, 4.0f) : 1.0f);
		ma_sound_start(sound);
		s_Audio.OneShotCount++;
		s_Audio.LastOneShot = path;
		ReleaseOneShots(false);
		s_Audio.OneShots.push_back(sound);
		return true;
	}

	bool AudioEngine::PlayOneShot(const std::string& path, float volume, const std::string& bus)
	{
		if (!s_Audio.Initialized)
			return false;
		ma_sound* sound = LoadOneShot(path, bus, false);
		if (!sound)
			return false;

		ma_sound_set_volume(sound, volume);
		ma_sound_start(sound);
		s_Audio.OneShotCount++;
		s_Audio.LastOneShot = path;

		ReleaseOneShots(false);
		s_Audio.OneShots.push_back(sound);
		return true;
	}

	void AudioEngine::SetListener(const glm::vec3& position, const glm::vec3& forward, const glm::vec3& up)
	{
		if (!s_Audio.Initialized)
			return;
		ma_engine_listener_set_position(&s_Audio.Engine, 0, position.x, position.y, position.z);
		ma_engine_listener_set_direction(&s_Audio.Engine, 0, forward.x, forward.y, forward.z);
		ma_engine_listener_set_world_up(&s_Audio.Engine, 0, up.x, up.y, up.z);
	}

	SceneAudio::SceneAudio(Scene& scene)
		: m_Scene(scene)
	{
	}

	SceneAudio::~SceneAudio()
	{
		for (auto& [uuid, sound] : m_Sounds)
		{
			ma_sound_stop(sound);
			ma_sound_uninit(sound);
			delete sound;
		}
		m_Sounds.clear();
	}

	ma_sound* SceneAudio::GetOrCreateSound(Entity entity)
	{
		if (!AudioEngine::IsInitialized() || !entity.HasComponent<AudioSourceComponent>())
			return nullptr;

		const AudioSourceComponent& source = entity.GetComponent<AudioSourceComponent>();
		const UUID uuid = entity.GetUUID();

		// A sound is made for one clip on one bus; changing either rebuilds it.
		const std::string bus = AudioEngine::IsBus(source.Bus) ? source.Bus : std::string("Effects");
		const std::string key = source.ClipPath + "|" + bus;
		auto it = m_Sounds.find(uuid);
		if (it != m_Sounds.end())
		{
			if (m_SoundKeys[uuid] == key)
				return it->second;
			ma_sound_stop(it->second);
			ma_sound_uninit(it->second);
			delete it->second;
			m_Sounds.erase(it);
		}

		if (source.ClipPath.empty())
			return nullptr;

		const std::filesystem::path path = ResolveAudioPath(source.ClipPath);
		const bool stream = FileSystem::GetFileSize(path).value_or(0) > 4 * 1024 * 1024;

		auto* sound = new ma_sound();
		ma_uint32 flags = stream ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE;
		if (!source.Spatial)
			flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;

		if (ma_sound_init_from_file(AudioEngine::GetEngine(), path.string().c_str(), flags, AudioEngine::GetBusGroup(bus), nullptr, sound) != MA_SUCCESS)
		{
			delete sound;
			BW_CORE_ERROR("Audio: could not load '{}' for '{}'", source.ClipPath, entity.GetName());
			m_SoundKeys[uuid] = key;
			return nullptr;
		}

		m_Sounds[uuid] = sound;
		m_SoundKeys[uuid] = key;
		ApplySettings(entity);
		return sound;
	}

	void SceneAudio::ApplySettings(Entity entity)
	{
		auto it = m_Sounds.find(entity.GetUUID());
		if (it == m_Sounds.end() || !entity.HasComponent<AudioSourceComponent>())
			return;

		const AudioSourceComponent& source = entity.GetComponent<AudioSourceComponent>();
		ma_sound* sound = it->second;
		ma_sound_set_volume(sound, std::max(source.Volume, 0.0f));
		ma_sound_set_pitch(sound, std::max(source.Pitch, 0.01f));
		ma_sound_set_looping(sound, source.Loop ? MA_TRUE : MA_FALSE);
		ma_sound_set_spatialization_enabled(sound, source.Spatial ? MA_TRUE : MA_FALSE);
		ma_sound_set_min_distance(sound, std::max(source.MinDistance, 0.01f));
		ma_sound_set_max_distance(sound, std::max(source.MaxDistance, source.MinDistance));
		ma_sound_set_attenuation_model(sound, ma_attenuation_model_inverse);
	}

	void SceneAudio::OnRuntimeStart()
	{
		auto view = m_Scene.GetAllEntitiesWith<AudioSourceComponent>();
		for (entt::entity handle : view)
		{
			Entity entity(handle, &m_Scene);
			if (entity.GetComponent<AudioSourceComponent>().PlayOnStart && m_Scene.IsActiveInHierarchy(entity))
				Play(entity);
		}
	}

	void SceneAudio::OnEntitiesLoaded(const std::vector<Entity>& entities)
	{
		for (Entity entity : entities)
		{
			const auto* source = entity.TryGetComponent<AudioSourceComponent>();
			if (source && source->PlayOnStart && m_Scene.IsActiveInHierarchy(entity))
				Play(entity);
		}
	}

	void SceneAudio::OnUpdate()
	{
		if (!AudioEngine::IsInitialized())
			return;

		// Listener: the first active AudioListener, otherwise the primary camera.
		Entity listener;
		auto listeners = m_Scene.GetActiveEntitiesWith<AudioListenerComponent>();
		for (entt::entity handle : listeners)
		{
			if (listeners.get<AudioListenerComponent>(handle).Active)
			{
				listener = Entity(handle, &m_Scene);
				break;
			}
		}
		if (!listener)
			listener = m_Scene.GetPrimaryCameraEntity();
		if (listener)
		{
			const glm::mat4 world = m_Scene.GetWorldTransform(listener);
			AudioEngine::SetListener(glm::vec3(world[3]), glm::normalize(-glm::vec3(world[2])), glm::normalize(glm::vec3(world[1])));
		}

		for (auto& [uuid, sound] : m_Sounds)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			if (!entity)
				continue;
			// Turning an entity off stops its sound; turning it on again doesn't restart it.
			if (!m_Scene.IsActiveInHierarchy(entity))
			{
				if (ma_sound_is_playing(sound))
				{
					ma_sound_stop(sound);
					ma_sound_seek_to_pcm_frame(sound, 0);
				}
				continue;
			}
			const glm::vec3 position = m_Scene.GetWorldPosition(entity);
			ma_sound_set_position(sound, position.x, position.y, position.z);
		}
	}

	void SceneAudio::OnEntityDestroyed(Entity entity)
	{
		auto it = m_Sounds.find(entity.GetUUID());
		if (it == m_Sounds.end())
			return;
		ma_sound_stop(it->second);
		ma_sound_uninit(it->second);
		delete it->second;
		m_Sounds.erase(it);
		m_SoundKeys.erase(entity.GetUUID());
	}

	bool SceneAudio::Play(Entity entity)
	{
		if (!m_Scene.IsActiveInHierarchy(entity))
			return false;
		ma_sound* sound = GetOrCreateSound(entity);
		if (!sound)
			return false;
		ApplySettings(entity);
		const glm::vec3 position = m_Scene.GetWorldPosition(entity);
		ma_sound_set_position(sound, position.x, position.y, position.z);
		ma_sound_seek_to_pcm_frame(sound, 0);
		return ma_sound_start(sound) == MA_SUCCESS;
	}

	void SceneAudio::Stop(Entity entity)
	{
		auto it = m_Sounds.find(entity.GetUUID());
		if (it != m_Sounds.end())
		{
			ma_sound_stop(it->second);
			ma_sound_seek_to_pcm_frame(it->second, 0);
		}
	}

	void SceneAudio::Pause(Entity entity)
	{
		auto it = m_Sounds.find(entity.GetUUID());
		if (it != m_Sounds.end())
			ma_sound_stop(it->second);
	}

	bool SceneAudio::IsPlaying(Entity entity) const
	{
		auto it = m_Sounds.find(entity.GetUUID());
		return it != m_Sounds.end() && ma_sound_is_playing(it->second);
	}

}
