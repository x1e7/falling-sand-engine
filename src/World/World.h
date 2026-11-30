#pragma once

#include "Core/Math.h"
#include "Core/Particle.h"
#include "World/Chunk.h" // CHUNK_SIZE/SHIFT/MASK and ChunkMeta
#include <cstdint>
#include <memory>
#include <vector>

class World {
public:
    World(int width, int height, ParticleRegistry& registry);
    ~World() = default;

    void tick(float deltaTime);
    void setParticle(int x, int y, ParticleId id, uint8_t age = 0);
    bool isInside(int x, int y) const;

    int getWidth() const { return m_width; }
    int getHeight() const { return m_height; }
    ParticleRegistry& getRegistry() { return m_registry; }
    const ParticleRegistry& getRegistry() const { return m_registry; }

    const uint8_t* idsData() const { return m_ids.data(); }
    const uint8_t* agesData() const { return m_ages.data(); }
    const uint8_t* brightnessData() const { return m_brightness.data(); }
    size_t totalCells() const { return static_cast<size_t>(m_width) * m_height; }

    void loadParticles(const uint8_t* data, size_t size);

    int getTicksLastFrame() const { return m_ticksLastFrame; }
    int getActiveChunks() const { return m_activeChunks; }
    int getTotalChunks() const { return m_chunksX * m_chunksY; }

    // --- Inline helpers
    inline size_t index(int x, int y) const {
        return static_cast<size_t>(y) * m_width + x;
    }
private:
    int m_width, m_height;
    int m_chunksX, m_chunksY;

    std::vector<uint8_t> m_ids;
    std::vector<uint8_t> m_ages;
    std::vector<uint8_t> m_brightness;

    struct ChunkMeta { int idleFrames = 0; };
    std::vector<ChunkMeta> m_chunkMetas;

    std::unique_ptr<uint32_t[]> m_movedThisFrame;
    int m_movedWords;

    ParticleRegistry& m_registry;
    uint32_t m_rngState = 0x9E3779B9u;
    ParticleId m_smokeId = ParticleRegistry::Empty;
    ParticleId m_fireId  = ParticleRegistry::Empty;

    int m_ticksLastFrame = 0;
    int m_activeChunks = 0;
    float m_accumulator = 0.0f;

    struct ChunkPos { int x, y; };
    std::vector<ChunkPos> m_activeList;

    static constexpr float FIXED_DT = 1.0f / 120.0f;
    static constexpr int IDLE_THRESHOLD = 60;

    // RNG helpers
    uint32_t nextRand() {
        uint32_t x = m_rngState;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        m_rngState = x;
        return x;
    }
    int randDir() { return static_cast<int>(nextRand() % 3u) - 1; }
    int randChance() { return static_cast<int>((nextRand() >> 8) % 100u); }
    uint8_t randBrightness() { return static_cast<uint8_t>(nextRand() >> 24); }

    // Bitmask helpers
    bool isMoved(size_t idx) const {
        return (m_movedThisFrame[idx >> 5] & (1u << (idx & 31))) != 0;
    }
    void setMoved(size_t idx) {
        m_movedThisFrame[idx >> 5] |= (1u << (idx & 31));
    }

    // Simulation core
    void updateCell(size_t idx);
    void updatePowder(size_t idx);
    void updateLiquid(size_t idx, const ParticlePhysics& ph);
    void updateGas(size_t idx);
    void updateFire(size_t idx);

    bool tryMove(size_t idx, const Vec2i* dirs, int count);
    bool tryMeltSelf(size_t idx, const ParticlePhysics& ph);
    bool tryMeltNeighbor(size_t idx);
    bool tryCorrode(size_t idx);
    void tryIgnite(size_t idx);

    void performSwap(size_t idxA, size_t idxB);
    void wakeChunk(size_t idx);
    void wakeNeighbors(int cx, int cy);
};
