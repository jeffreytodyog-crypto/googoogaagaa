#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>
#include <Geode/modify/GameObject.hpp>
#include <Geode/modify/EffectGameObject.hpp>
#include <Geode/modify/HardStreak.hpp>
#include <Geode/binding/RingObject.hpp>
#include <Geode/binding/GameManager.hpp>
#include <Geode/binding/LevelSettingsObject.hpp>
#include <Windows.h>
#include <cstdio>
#include <vector>

using namespace geode::prelude;

class TrajectoryBufferSim {
private:
    PlayerObject* m_simPlayer1 = nullptr;
    PlayerObject* m_simPlayer2 = nullptr;

    bool m_simulating = false;
    bool m_firingBuffered = false;
    bool m_simulationDead = false;
    bool m_simInputHolding = false;

    bool m_physicalHolding = false;
    bool m_gameHolding = false;
    bool m_bufferedIsPlayer1 = true;

    int  m_presetIndex = 2; // Default: Preset 3 (Normal 4 / Wave 4)
    bool m_enabled = true;
    bool m_debugLog = true; // Press F7 in-level to toggle verbose logs
    int  m_maxTicksNormal = 4;
    int  m_maxTicksWave = 4;

    int  m_waitTicks = -1;
    bool m_bufferedPush = true;
    float m_frameDt = 0.25f;

    static constexpr int kMaxDelayFrames = 8;

    std::vector<GameObject*> m_collisionScratch;

    PlayerObject* createTrajectoryPlayer() {
        PlayLayer* pl = PlayLayer::get();
        if (!pl || !pl->m_objectLayer) return nullptr;

        // Pass playLayer = false so the clone doesn't act as a real PlayLayer player.
        PlayerObject* player = PlayerObject::create(1, 1, pl, pl, false);
        if (!player) return nullptr;
        player->retain();
        player->setPosition({0, 105});
        player->m_lastPosition = {0, 105};
        player->setVisible(false);
        player->unscheduleUpdate();
        pl->m_objectLayer->addChild(player);
        return player;
    }

    void resetCollisionLog(PlayerObject* self) {
        if (self->m_collisionLogTop) self->m_collisionLogTop->removeAllObjects();
        if (self->m_collisionLogBottom) self->m_collisionLogBottom->removeAllObjects();
        if (self->m_collisionLogLeft) self->m_collisionLogLeft->removeAllObjects();
        if (self->m_collisionLogRight) self->m_collisionLogRight->removeAllObjects();
    }

    bool isTwoPlayerMode(PlayLayer* pl) const {
        if (pl->m_levelSettings) return pl->m_levelSettings->m_twoPlayerMode;
        return pl->m_level && pl->m_level->m_twoPlayerMode;
    }

    bool getLiveJumpHolding(PlayerObject* real) const {
        if (!real) return false;
        auto it = real->m_holdingButtons.find(static_cast<int>(PlayerButton::Jump));
        return it != real->m_holdingButtons.end() && it->second;
    }

    void applyPreset(int index) {
        m_presetIndex = index % 7;
        m_waitTicks = -1;

        switch (m_presetIndex) {
            case 0: m_enabled = true;  m_maxTicksNormal = 2; m_maxTicksWave = 2; break; //  8.3ms wave @ 240 TPS
            case 1: m_enabled = true;  m_maxTicksNormal = 3; m_maxTicksWave = 3; break; // 12.5ms wave
            case 2: m_enabled = true;  m_maxTicksNormal = 4; m_maxTicksWave = 4; break; // 16.7ms wave
            case 3: m_enabled = true;  m_maxTicksNormal = 6; m_maxTicksWave = 5; break; // 20.8ms wave
            case 4: m_enabled = true;  m_maxTicksNormal = 8; m_maxTicksWave = 6; break; // 25.0ms wave
            case 5: m_enabled = true;  m_maxTicksNormal = 8; m_maxTicksWave = 8; break; // 33.3ms wave
            case 6: m_enabled = false; m_maxTicksNormal = 0; m_maxTicksWave = 0; break; // OFF
        }
    }

    void syncSimPlayer(PlayerObject* sim, PlayerObject* real) {
        sim->setVisible(false);
        sim->copyAttributes(real);
        sim->setPosition(real->getPosition());
        sim->m_lastPosition = real->m_lastPosition;
        sim->setScale(real->getScale());
        sim->setContentSize(real->getContentSize());

        sim->m_width           = real->m_width;
        sim->m_height          = real->m_height;
        sim->m_gravityMod      = real->m_gravityMod;
        sim->m_isOnGround      = real->m_isOnGround;
        sim->m_touchingGround  = real->m_touchingGround;
        sim->m_isUpsideDown    = real->m_isUpsideDown;
        sim->m_vehicleSize     = real->m_vehicleSize;
        sim->m_playerSpeed     = real->m_playerSpeed;
        sim->m_yVelocity       = real->m_yVelocity;
        sim->m_gravity         = real->m_gravity;
        sim->m_speedMultiplier = real->m_speedMultiplier;
        sim->m_yStart          = real->m_yStart;
        sim->m_slopeStartTime  = real->m_slopeStartTime;
        sim->m_slopeVelocity   = real->m_slopeVelocity;

        sim->m_isOnSlope        = real->m_isOnSlope;
        sim->m_wasOnSlope       = real->m_wasOnSlope;
        sim->m_currentSlope     = real->m_currentSlope;
        sim->m_lastGroundObject = real->m_lastGroundObject;
        sim->m_isDashing        = real->m_isDashing;
        sim->m_dashRing         = real->m_dashRing;
        sim->m_isPlatformer     = real->m_isPlatformer;
        sim->m_isSideways       = real->m_isSideways;

        sim->m_isShip    = real->m_isShip;
        sim->m_isBall    = real->m_isBall;
        sim->m_isBird    = real->m_isBird;
        sim->m_isDart    = real->m_isDart;
        sim->m_isRobot   = real->m_isRobot;
        sim->m_isSpider  = real->m_isSpider;
        sim->m_isSwing   = real->m_isSwing;

        sim->m_holdingButtons = real->m_holdingButtons;
        sim->m_jumpBuffered   = real->m_jumpBuffered;
        sim->m_stateRingJump  = real->m_stateRingJump;

        sim->m_isDead = false;
        sim->resetTouchedRings(true);
    }

    bool isCollisionRelevant(GameObject* obj) const {
        if (!obj) return false;
        switch (obj->m_objectType) {
            case GameObjectType::Solid:
            case GameObjectType::Hazard:
            case GameObjectType::AnimatedHazard:
            case GameObjectType::Breakable:
            case GameObjectType::CollisionObject:
            case GameObjectType::Slope:
                return true;
            default:
                return false;
        }
    }

    float getValidDt() const {
        if (m_frameDt >= 0.1f && m_frameDt <= 0.55f) return m_frameDt;
        return 0.25f;
    }

public:
    TrajectoryBufferSim() {
        applyPreset(m_presetIndex);
    }

    void init() {
        quit();
        PlayLayer* pl = PlayLayer::get();
        if (!pl) return;

        applyPreset(m_presetIndex);
        m_simPlayer1 = createTrajectoryPlayer();
        m_simPlayer2 = createTrajectoryPlayer();
    }

    void resetAttempt() {
        m_waitTicks = -1;
        m_gameHolding = false;
        m_physicalHolding = false;
        m_bufferedIsPlayer1 = true;
    }

    void quit() {
        if (m_simPlayer1) {
            m_simPlayer1->removeFromParentAndCleanup(true);
            m_simPlayer1->release();
            m_simPlayer1 = nullptr;
        }
        if (m_simPlayer2) {
            m_simPlayer2->removeFromParentAndCleanup(true);
            m_simPlayer2->release();
            m_simPlayer2 = nullptr;
        }
        m_simulating = false;
        m_firingBuffered = false;
        resetAttempt();
    }

    void cyclePreset() {
        applyPreset(m_presetIndex + 1);
        printf("[InputBuffer] F6 Cycle -> Preset %d | Enabled: %s | Normal: %d | Wave: %d\n",
            m_presetIndex + 1, m_enabled ? "ON" : "OFF", m_maxTicksNormal, m_maxTicksWave);
    }

    void toggleDebugLog() {
        m_debugLog = !m_debugLog;
        printf("[InputBuffer] F7 Debug Log -> %s\n", m_debugLog ? "ON" : "OFF");
    }

    bool isSimulating() const { return m_simulating; }
    bool isFiringBuffered() const { return m_firingBuffered; }
    bool isSimulationPlayer(PlayerObject* player) const {
        return player && (player == m_simPlayer1 || player == m_simPlayer2);
    }
    bool canSimulateRingActivation(PlayerObject* player, EffectGameObject* object) const {
        return m_simulating && m_simInputHolding && isSimulationPlayer(player) &&
               geode::cast::typeinfo_cast<RingObject*>(object);
    }

    bool checkSimulationDeath(PlayerObject* player) {
        if (m_simulating && (player == m_simPlayer1 || player == m_simPlayer2)) {
            m_simulationDead = true;
            return true;
        }
        if (!m_simulating) {
            resetAttempt();
        }
        return false;
    }

    void setFrameDelta(float dt) {
        // Ignore tiny CBF/CBS substeps so simulations keep real physics step size.
        // 0.1f..0.55f covers ~120 TPS (0.5f) through ~600 TPS (0.1f); vanilla 240 TPS is 0.25f.
        if (dt >= 0.1f && dt <= 0.55f) {
            m_frameDt = dt;
        }
    }

    int getSurvivalTicks(PlayLayer* pl, PlayerObject* realP1, PlayerObject* realP2,
                         bool isDual, int delayFrames, bool actionPush,
                         int maxTicks, bool returnTotalTicks = false) {
        if (!pl || !m_simPlayer1 || !realP1) return 0;

        m_simulating = true;
        m_simulationDead = false;

        syncSimPlayer(m_simPlayer1, realP1);
        if (isDual && m_simPlayer2 && realP2) {
            syncSimPlayer(m_simPlayer2, realP2);
        }

        // Read the real player's live holding state instead of trusting cached flags,
        // and restore jump-buffer flags so initializing hold state doesn't inject a phantom jump.
        bool preInputHolding = getLiveJumpHolding(realP1);
        bool savedJumpBufP1  = realP1->m_jumpBuffered;
        bool savedRingJumpP1 = realP1->m_stateRingJump;
        bool savedJumpBufP2  = (isDual && realP2) ? realP2->m_jumpBuffered : false;
        bool savedRingJumpP2 = (isDual && realP2) ? realP2->m_stateRingJump : false;

        m_simInputHolding = preInputHolding;
        if (preInputHolding) {
            m_simPlayer1->pushButton(PlayerButton::Jump);
            if (isDual && m_simPlayer2) m_simPlayer2->pushButton(PlayerButton::Jump);
        } else {
            m_simPlayer1->releaseButton(PlayerButton::Jump);
            if (isDual && m_simPlayer2) m_simPlayer2->releaseButton(PlayerButton::Jump);
        }
        m_simPlayer1->m_jumpBuffered  = savedJumpBufP1;
        m_simPlayer1->m_stateRingJump = savedRingJumpP1;
        if (isDual && m_simPlayer2 && realP2) {
            m_simPlayer2->m_jumpBuffered  = savedJumpBufP2;
            m_simPlayer2->m_stateRingJump = savedRingJumpP2;
        }

        float dt = getValidDt();
        int survived = 0;
        int elapsedTicks = 0;
        bool reachedInput = false;

        for (int i = 0; i < delayFrames + maxTicks; i++) {
            if (i == delayFrames) {
                reachedInput = true;
                m_simInputHolding = actionPush;
                if (actionPush) {
                    m_simPlayer1->pushButton(PlayerButton::Jump);
                    if (isDual && m_simPlayer2) m_simPlayer2->pushButton(PlayerButton::Jump);
                } else {
                    m_simPlayer1->releaseButton(PlayerButton::Jump);
                    if (isDual && m_simPlayer2) m_simPlayer2->releaseButton(PlayerButton::Jump);
                }
            }

            // Match GD tick order: clear log -> update -> checkCollisions -> updateRotation -> save m_lastPosition.
            resetCollisionLog(m_simPlayer1);
            m_simPlayer1->update(dt);
            if (isDual && m_simPlayer2 && realP2) {
                resetCollisionLog(m_simPlayer2);
                m_simPlayer2->update(dt);
            }
            if (m_simulationDead) break;

            pl->checkCollisions(m_simPlayer1, dt, false);
            if (m_simulationDead) break;
            m_simPlayer1->updateRotation(dt);
            m_simPlayer1->m_lastPosition = m_simPlayer1->getPosition();

            if (isDual && m_simPlayer2 && realP2) {
                pl->checkCollisions(m_simPlayer2, dt, false);
                if (m_simulationDead) break;
                m_simPlayer2->updateRotation(dt);
                m_simPlayer2->m_lastPosition = m_simPlayer2->getPosition();
            }

            elapsedTicks++;
            if (i >= delayFrames) {
                survived++;
            }
        }

        m_simulating = false;
        if (returnTotalTicks) return reachedInput ? elapsedTicks : 0;
        return survived;
    }

    bool interceptInput(GJBaseGameLayer* layer, bool push, bool isPlayer1) {
        PlayLayer* pl = PlayLayer::get();
        if (!pl) return true;

        // Match GJBaseGameLayer::handleButton's Flip 2-Player Controls ("0010") XOR
        // so Up Arrow (isPlayer1 == false) is processed on 1-player levels.
        bool effectiveIsPlayer1 = isPlayer1;
        if (!pl->m_isPlatformer && !pl->m_useReplay) {
            effectiveIsPlayer1 ^= GameManager::sharedState()->getGameVariable("0010");
        }

        bool isTwoPlayerControl = isTwoPlayerMode(pl);
        bool isDual = pl->m_gameState.m_isDualMode && pl->m_player2 != nullptr && !isTwoPlayerControl;

        if (isTwoPlayerControl && !effectiveIsPlayer1) {
            return true; // Genuine P2 input in a real 2P level
        }

        m_bufferedIsPlayer1 = isPlayer1;
        m_physicalHolding = push;

        if (!m_enabled) {
            m_gameHolding = push;
            return true;
        }

        PlayerObject* p1 = layer->m_player1;
        PlayerObject* p2 = isDual ? pl->m_player2 : nullptr;
        if (!p1 || p1->m_isDead) {
            m_waitTicks = -1;
            m_gameHolding = push;
            return true;
        }

        if (p1->m_isShip || (isDual && p2 && p2->m_isShip)) {
            m_waitTicks = -1;
            m_gameHolding = push;
            return true;
        }

        if (m_waitTicks >= 0) {
            if (push != m_bufferedPush) {
                m_waitTicks = -1;
                m_gameHolding = push;
                return true;
            }
            return false;
        }

        bool isWave = p1->m_isDart || (isDual && p2 && p2->m_isDart);
        bool isMiniWave = (p1->m_isDart && p1->m_vehicleSize < 1.0f) ||
                          (isDual && p2 && p2->m_isDart && p2->m_vehicleSize < 1.0f);

        bool releaseAffectsPhysics = p1->m_isDart || p1->m_isRobot ||
                                     p1->m_isBird || p1->m_isSwing ||
                                     (isDual && p2 && (p2->m_isDart || p2->m_isRobot ||
                                                       p2->m_isBird || p2->m_isSwing));
        if (!push && !releaseAffectsPhysics) {
            m_gameHolding = false;
            return true;
        }

        const char* act = push ? "PRESS" : "RELEASE";

        int targetHorizon = isMiniWave ? 40 : (isWave ? 60 : 120);
        int maxDelayFrames = isWave ? m_maxTicksWave : m_maxTicksNormal;
        if (maxDelayFrames > kMaxDelayFrames) maxDelayFrames = kMaxDelayFrames;

        int ticksFrame0 = getSurvivalTicks(pl, p1, p2, isDual, 0, push, targetHorizon, isWave);

        if (ticksFrame0 >= targetHorizon) {
            if (m_debugLog) {
                printf("[InputBuffer] %s (rawP1=%d) -> OK at Frame0 (%d/%d)\n",
                    act, isPlayer1 ? 1 : 0, ticksFrame0, targetHorizon);
            }
            m_gameHolding = push;
            return true;
        }

        int bestDelay = 0;
        int bestTicks = ticksFrame0;
        int minimumUsefulGain = 2;

        for (int delay = 1; delay <= maxDelayFrames; delay++) {
            int ticks = getSurvivalTicks(pl, p1, p2, isDual, delay, push, targetHorizon, isWave);

            if (isWave) {
                if (ticks <= delay) continue;
                int postInputTicks = ticks - delay;
                if (ticks >= delay + targetHorizon &&
                    postInputTicks >= ticksFrame0 + minimumUsefulGain) {
                    bestDelay = delay;
                    bestTicks = postInputTicks;
                    break;
                }
                if (postInputTicks > bestTicks) {
                    bestDelay = delay;
                    bestTicks = postInputTicks;
                }
            } else {
                if (ticks > bestTicks) {
                    bestTicks = ticks;
                    bestDelay = delay;
                }
                if (ticks >= targetHorizon && ticks >= ticksFrame0 + minimumUsefulGain) {
                    bestDelay = delay;
                    bestTicks = ticks;
                    break;
                }
            }
        }

        if (bestDelay > 0 && bestTicks >= ticksFrame0 + minimumUsefulGain) {
            printf("[InputBuffer] *** SAVED +%d TICKS %s! (rawP1=%d | Frame0: %d -> Delayed: %d) [Limit: %d] ***\n",
                bestDelay, act, isPlayer1 ? 1 : 0, ticksFrame0, bestTicks, maxDelayFrames);

            m_bufferedPush = push;
            // Tick 0 executes right after handleButton in the current update(),
            // so bestDelay - 1 waits the exact simulated number of ticks.
            m_waitTicks = bestDelay - 1;
            return false;
        }

        if (m_debugLog) {
            printf("[InputBuffer] %s (rawP1=%d) -> NO SAVE (Frame0: %d | Best: %d @ +%d | Limit: %d)\n",
                act, isPlayer1 ? 1 : 0, ticksFrame0, bestTicks, bestDelay, maxDelayFrames);
        }

        m_gameHolding = push;
        return true;
    }

    void onPlayerUpdate(PlayerObject* player) {
        PlayLayer* pl = PlayLayer::get();
        if (!pl || player != pl->m_player1) return;

        if (GetAsyncKeyState(VK_F6) & 1) {
            cyclePreset();
        }
        if (GetAsyncKeyState(VK_F7) & 1) {
            toggleDebugLog();
        }

        if (!m_enabled) return;

        if (player->m_isShip ||
            (pl->m_gameState.m_isDualMode && pl->m_player2 && pl->m_player2->m_isShip)) {
            m_waitTicks = -1;
            if (m_gameHolding != m_physicalHolding) {
                m_SimFireButton(pl, m_physicalHolding);
            }
            return;
        }

        if (m_waitTicks == 0) {
            m_SimFireButton(pl, m_bufferedPush);
            m_waitTicks = -1;
        } else if (m_waitTicks > 0) {
            m_waitTicks--;
        } else if (m_waitTicks == -1) {
            if (m_gameHolding != m_physicalHolding) {
                m_SimFireButton(pl, m_physicalHolding);
            }
        }
    }

    void m_SimFireButton(PlayLayer* pl, bool push) {
        m_firingBuffered = true;
        m_gameHolding = push;
        // A single handleButton call already drives both players in non-2P dual mode.
        pl->handleButton(push, 1, m_bufferedIsPlayer1);
        m_firingBuffered = false;
    }

    void doSimCollisionCheck(GJBaseGameLayer* layer, PlayerObject* player,
                             std::vector<GameObject*>* vec, int objectsCount, float dt) {
        m_collisionScratch.clear();
        m_collisionScratch.reserve(objectsCount);
        for (int i = 0; i < objectsCount; i++) {
            GameObject* obj = vec->at(i);
            if (isCollisionRelevant(obj)) m_collisionScratch.push_back(obj);
        }
        layer->GJBaseGameLayer::collisionCheckObjects(player, &m_collisionScratch,
                                                      static_cast<int>(m_collisionScratch.size()), dt);
    }
};

static TrajectoryBufferSim s_sim;

$on_mod(Loaded) {
    AllocConsole();
    FILE* f;
    freopen_s(&f, "CONOUT$", "w", stdout);
    SetConsoleTitleA("GuacTuah - Live Console");
    printf("============================================================\n");
    printf(" [InputBuffer] v5.5 LOADED (Up Arrow + Physics + Dual Fix)\n");
    printf(" [InputBuffer] F6: Cycle preset | F7: Toggle verbose log\n");
    printf("============================================================\n");
}

class $modify(BufPlayLayer, PlayLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriority("PlayLayer::destroyPlayer", -1000000);
        (void)self.setHookPriority("PlayLayer::playEndAnimationToPos", -1000000);
        (void)self.setHookPriority("PlayLayer::flipGravity", -1000000);
    }

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        s_sim.init();
        return true;
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        s_sim.resetAttempt();
    }

    void destroyPlayer(PlayerObject* player, GameObject* gameObject) {
        if (s_sim.checkSimulationDeath(player)) return;
        PlayLayer::destroyPlayer(player, gameObject);
    }

    void playEndAnimationToPos(cocos2d::CCPoint p0) {
        if (s_sim.isSimulating()) return;
        PlayLayer::playEndAnimationToPos(p0);
    }

    void flipGravity(PlayerObject* p0, bool p1, bool p2) {
        if (s_sim.isSimulating()) return;
        PlayLayer::flipGravity(p0, p1, p2);
    }

    void onQuit() {
        PlayLayer::onQuit();
        s_sim.quit();
    }
};

class $modify(BufEditorLayer, LevelEditorLayer) {
    bool init(GJGameLevel* level, bool unk) {
        bool res = LevelEditorLayer::init(level, unk);
        s_sim.quit();
        return res;
    }
};

class $modify(BufHardStreak, HardStreak) {
    static void onModify(auto& self) { (void)self.setHookPriority("HardStreak::addPoint", -1000000); }
    void addPoint(cocos2d::CCPoint p0) {
        if (s_sim.isSimulating()) return;
        HardStreak::addPoint(p0);
    }
};

class $modify(BufEffectGameObject, EffectGameObject) {
    static void onModify(auto& self) { (void)self.setHookPriority("EffectGameObject::triggerObject", -1000000); }
    void triggerObject(GJBaseGameLayer* p0, int p1, const std::vector<int>* p2) {
        if (s_sim.isSimulating()) return;
        EffectGameObject::triggerObject(p0, p1, p2);
    }
};

class $modify(BufGameObject, GameObject) {
    static void onModify(auto& self) { (void)self.setHookPriority("GameObject::playShineEffect", -1000000); }
    void playShineEffect() {
        if (s_sim.isSimulating()) return;
        GameObject::playShineEffect();
    }
};

class $modify(BufPlayerObject, PlayerObject) {
    static void onModify(auto& self) {
        (void)self.setHookPriority("PlayerObject::playSpiderDashEffect", -1000000);
        (void)self.setHookPriority("PlayerObject::incrementJumps", -1000000);
        (void)self.setHookPriority("PlayerObject::ringJump", -1000000);
    }

    void playSpiderDashEffect(cocos2d::CCPoint from, cocos2d::CCPoint to) {
        if (s_sim.isSimulating()) return;
        PlayerObject::playSpiderDashEffect(from, to);
    }

    void incrementJumps() {
        if (s_sim.isSimulating() && !s_sim.isSimulationPlayer(this)) return;
        PlayerObject::incrementJumps();
    }

    void update(float dt) {
        PlayLayer* pl = PlayLayer::get();
        if (pl && !s_sim.isSimulating() && this == pl->m_player1) {
            s_sim.setFrameDelta(dt);
            s_sim.onPlayerUpdate(this);
        }
        PlayerObject::update(dt);
    }

    void ringJump(RingObject* p0, bool p1) {
        if (s_sim.isSimulating() && !s_sim.isSimulationPlayer(this)) return;
        PlayerObject::ringJump(p0, p1);
    }
};

class $modify(BufBaseGameLayer, GJBaseGameLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriority("GJBaseGameLayer::canBeActivatedByPlayer", -1000000);
        (void)self.setHookPriority("GJBaseGameLayer::handleButton", -1000000);
        (void)self.setHookPriority("GJBaseGameLayer::collisionCheckObjects", -1000000);
        (void)self.setHookPriority("GJBaseGameLayer::playerTouchedRing", -1000000);
    }

    bool canBeActivatedByPlayer(PlayerObject* p0, EffectGameObject* p1) {
        if (s_sim.isSimulating()) return s_sim.canSimulateRingActivation(p0, p1);
        return GJBaseGameLayer::canBeActivatedByPlayer(p0, p1);
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        if (!s_sim.isSimulating() && !s_sim.isFiringBuffered() && button == 1 && PlayLayer::get()) {
            if (!s_sim.interceptInput(this, down, isPlayer1)) return;
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    void collisionCheckObjects(PlayerObject* player, std::vector<GameObject*>* vec, int objectsCount, float dt) {
        if (s_sim.isSimulating()) {
            s_sim.doSimCollisionCheck(this, player, vec, objectsCount, dt);
            return;
        }
        GJBaseGameLayer::collisionCheckObjects(player, vec, objectsCount, dt);
    }

    void playerTouchedRing(PlayerObject* player, RingObject* ring) {
        if (s_sim.isSimulating()) {
            if (s_sim.canSimulateRingActivation(player, ring)) {
                player->ringJump(ring, true);
            }
            return;
        }
        GJBaseGameLayer::playerTouchedRing(player, ring);
    }
};
