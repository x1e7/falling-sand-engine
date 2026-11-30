#include "World/World.h"
#include <algorithm>
#include <cstring>

World::World(int width, int height, ParticleRegistry& registry)
: m_width(width), m_height(height), m_registry(registry) {
    m_chunksX = (width + CHUNK_SIZE - 1) >> CHUNK_SHIFT;
    m_chunksY = (height + CHUNK_SIZE - 1) >> CHUNK_SHIFT;

    const size_t totalCells = static_cast<size_t>(m_width) * m_height;
    m_ids.resize(totalCells);
    m_ages.resize(totalCells);
    m_brightness.resize(totalCells);
    m_chunkMetas.resize(static_cast<size_t>(m_chunksX) * m_chunksY);

    m_movedWords = (totalCells + 31) / 32;
    m_movedThisFrame = std::make_unique<uint32_t[]>(m_movedWords);

    m_smokeId = m_registry.findId("Smoke");
    m_fireId = m_registry.findId("Fire");
}

void World::loadParticles(const uint8_t* data, size_t size) {
    if (size != totalCells() * 2) return;
    const uint8_t* ptr = data;
    for (size_t i = 0; i < totalCells(); ++i) {
        m_ids[i] = *ptr++;
        m_ages[i] = *ptr++;
        m_brightness[i] = (m_ids[i] != ParticleRegistry::Empty) ? randBrightness() : 0;
    }
}

void World::tick(float deltaTime) {
    m_accumulator = std::min(m_accumulator + deltaTime, 0.1f);
    m_ticksLastFrame = 0;
    m_activeChunks = 0;

    while (m_accumulator >= FIXED_DT) {
        std::memset(m_movedThisFrame.get(), 0, m_movedWords * sizeof(uint32_t));
        m_activeList.clear();

        // Phase 1: Collect fresh activity sources and increment idle counters
        for (int cy = 0; cy < m_chunksY; ++cy) {
            for (int cx = 0; cx < m_chunksX; ++cx) {
                ChunkMeta& meta = m_chunkMetas[cy * m_chunksX + cx];
                if (meta.idleFrames <= IDLE_THRESHOLD) {
                    if (meta.idleFrames == 0) {
                        m_activeList.push_back({cx, cy});
                    }
                    meta.idleFrames++;
                    m_activeChunks++;
                }
            }
        }

        // Phase 2: Wake direct neighbors of sources ONLY
        for (const auto& pos : m_activeList) {
            wakeNeighbors(pos.x, pos.y);
        }

        // Phase 3: Simulate all active chunks using SoA arrays
        for (int cy = 0; cy < m_chunksY; ++cy) {
            for (int cx = 0; cx < m_chunksX; ++cx) {
                const ChunkMeta& meta = m_chunkMetas[cy * m_chunksX + cx];
                if (meta.idleFrames > IDLE_THRESHOLD) continue;

                const int baseX = cx << CHUNK_SHIFT;
                const int baseY = cy << CHUNK_SHIFT;
                const int maxX = std::min(baseX + CHUNK_SIZE, m_width);
                const int maxY = std::min(baseY + CHUNK_SIZE, m_height);

                for (int y = maxY - 1; y >= baseY; --y) {
                    for (int x = baseX; x < maxX; ++x) {
                        updateCell(index(x, y));
                    }
                }
            }
        }

        m_accumulator -= FIXED_DT;
        m_ticksLastFrame++;
    }
}

void World::updateCell(size_t idx) {
    if (isMoved(idx)) return;

    uint8_t id = m_ids[idx];
    if (id == ParticleRegistry::Empty) {
        m_ages[idx] = 0;
        return;
    }

    if (m_ages[idx] < 255) ++m_ages[idx];

    const ParticlePhysics& ph = m_registry.physics(id);
    if ((ph.flags & ParticleFlags::CanMelt) && tryMeltSelf(idx, ph)) return;

    switch (ph.state) {
        case PhysicalState::Powder: updatePowder(idx); break;
        case PhysicalState::Liquid: updateLiquid(idx, ph); break;
        case PhysicalState::Gas:    updateGas(idx); break;
        case PhysicalState::Fire:   updateFire(idx); break;
        default: break;
    }
}

void World::updatePowder(size_t idx) {
    const int dx = randDir();
    const Vec2i dirs[3] = {{0, 1}, {dx, 1}, {-dx, 1}};
    tryMove(idx, dirs, 3);
}

void World::updateLiquid(size_t idx, const ParticlePhysics& ph) {
    if ((ph.flags & ParticleFlags::IsCorrosive) && tryCorrode(idx)) return;
    if ((ph.flags & ParticleFlags::IsHot) && tryMeltNeighbor(idx)) return;
    const int dx = randDir();
    const Vec2i dirs[5] = {{0, 1}, {dx, 1}, {-dx, 1}, {dx, 0}, {-dx, 0}};
    tryMove(idx, dirs, 5);
}

void World::updateGas(size_t idx) {
    if (randChance() < 5) {
        m_ids[idx] = ParticleRegistry::Empty;
        m_ages[idx] = 0;
        wakeChunk(idx);
        return;
    }
    const int dx = randDir();
    const Vec2i dirs[5] = {{0, -1}, {dx, -1}, {-dx, -1}, {dx, 0}, {-dx, 0}};
    tryMove(idx, dirs, 5);
}

void World::updateFire(size_t idx) {
    if (m_ages[idx] > 20 && randChance() < (65 + m_ages[idx])) {
        m_ids[idx] = (m_smokeId != ParticleRegistry::Empty) ? m_smokeId : ParticleRegistry::Empty;
        m_ages[idx] = 0;
        m_brightness[idx] = randBrightness();
        wakeChunk(idx);
        return;
    }
    const int dx = randDir();
    const Vec2i dirs[3] = {{0, -1}, {dx, -1}, {-dx, -1}};
    tryMove(idx, dirs, 3);
    if (randChance() < 15) tryIgnite(idx);
}

bool World::tryMove(size_t idx, const Vec2i* dirs, int count) {
    // Восстанавливаем координаты из индекса (быстрая операция)
    const int y = static_cast<int>(idx / m_width);
    const int x = static_cast<int>(idx % m_width);
    const uint8_t myId = m_ids[idx];

    for (int i = 0; i < count; ++i) {
        const int nx = x + dirs[i].x;
        const int ny = y + dirs[i].y;
        if (!isInside(nx, ny)) continue;

        const size_t nIdx = index(nx, ny);
        if (isMoved(nIdx)) continue;

        if (m_registry.canDisplace(myId, m_ids[nIdx])) {
            performSwap(idx, nIdx);
            return true;
        }
    }
    return false;
}

bool World::tryMeltSelf(size_t idx, const ParticlePhysics& ph) {
    if (ph.meltInto == ParticleRegistry::Empty || randChance() >= 10) return false;

    const int y = static_cast<int>(idx / m_width);
    const int x = static_cast<int>(idx % m_width);

    for (int dy = -1; dy <= 0; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dy) continue;
            const int nx = x + dx, ny = y + dy;
            if (!isInside(nx, ny)) continue;

            const size_t nIdx = index(nx, ny);
            if (m_registry.physics(m_ids[nIdx]).flags & ParticleFlags::IsHot) {
                m_ids[idx] = ph.meltInto;
                m_ages[idx] = 0;
                m_brightness[idx] = randBrightness();
                wakeChunk(idx);
                return true;
            }
        }
    }
    return false;
}

bool World::tryMeltNeighbor(size_t idx) {
    if (randChance() >= 1) return false;

    const int y = static_cast<int>(idx / m_width);
    const int x = static_cast<int>(idx % m_width);

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dy) continue;
            const int nx = x + dx, ny = y + dy;
            if (!isInside(nx, ny)) continue;

            const size_t nIdx = index(nx, ny);
            if (m_ids[nIdx] == ParticleRegistry::Empty) continue;

            const ParticlePhysics& nph = m_registry.physics(m_ids[nIdx]);
            if ((nph.flags & ParticleFlags::CanMelt) && nph.meltInto != ParticleRegistry::Empty) {
                m_ids[nIdx] = nph.meltInto;
                m_ages[nIdx] = 0;
                m_brightness[nIdx] = randBrightness();
                wakeChunk(nIdx);
                return true;
            }
        }
    }
    return false;
}

bool World::tryCorrode(size_t idx) {
    static constexpr int8_t offs[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};

    const int y = static_cast<int>(idx / m_width);
    const int x = static_cast<int>(idx % m_width);

    for (const auto& o : offs) {
        const int nx = x + o[0], ny = y + o[1];
        if (!isInside(nx, ny)) continue;

        const size_t nIdx = index(nx, ny);
        if (m_ids[nIdx] != ParticleRegistry::Empty &&
            (m_registry.physics(m_ids[nIdx]).flags & ParticleFlags::IsCorrodible)) {

            m_ids[nIdx] = ParticleRegistry::Empty;
            m_ages[nIdx] = 0;
            m_ids[idx] = ParticleRegistry::Empty;
            m_ages[idx] = 0;
            wakeChunk(nIdx);
            wakeChunk(idx);
            return true;
        }
    }
    return false;
}

void World::tryIgnite(size_t idx) {
    if (m_fireId == ParticleRegistry::Empty) return;

    const int y = static_cast<int>(idx / m_width);
    const int x = static_cast<int>(idx % m_width);

    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            if (!dx && !dy) continue;
            const int nx = x + dx, ny = y + dy;
            if (!isInside(nx, ny)) continue;

            const size_t nIdx = index(nx, ny);
            if (m_ids[nIdx] != ParticleRegistry::Empty &&
                (m_registry.physics(m_ids[nIdx]).flags & ParticleFlags::CanIgnite)) {

                m_ids[nIdx] = m_fireId;
                m_ages[nIdx] = 0;
                m_brightness[nIdx] = randBrightness();
                wakeChunk(nIdx);
            }
        }
    }
}

void World::performSwap(size_t idxA, size_t idxB) {
    std::swap(m_ids[idxA], m_ids[idxB]);
    std::swap(m_ages[idxA], m_ages[idxB]);
    std::swap(m_brightness[idxA], m_brightness[idxB]);
    setMoved(idxA);
    setMoved(idxB);
    wakeChunk(idxA);
    wakeChunk(idxB);
}

void World::setParticle(int x, int y, ParticleId id, uint8_t age) {
    if (!isInside(x, y)) return;
    size_t idx = index(x, y);
    m_ids[idx] = id;
    m_ages[idx] = age;
    m_brightness[idx] = (id != ParticleRegistry::Empty) ? randBrightness() : 0;
    wakeChunk(idx);
}

void World::wakeChunk(size_t idx) {
    const int y = static_cast<int>(idx / m_width);
    const int x = static_cast<int>(idx % m_width);
    const int cx = x >> CHUNK_SHIFT;
    const int cy = y >> CHUNK_SHIFT;
    m_chunkMetas[cy * m_chunksX + cx].idleFrames = 0;
}

void World::wakeNeighbors(int cx, int cy) {
    static constexpr int8_t offs[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (const auto& o : offs) {
        const int nx = cx + o[0];
        const int ny = cy + o[1];
        if (nx >= 0 && nx < m_chunksX && ny >= 0 && ny < m_chunksY) {
            ChunkMeta& c = m_chunkMetas[ny * m_chunksX + nx];
            if (c.idleFrames > 1) c.idleFrames = 1;
        }
    }
}

bool World::isInside(int x, int y) const {
    return x >= 0 && x < m_width && y >= 0 && y < m_height;
}
