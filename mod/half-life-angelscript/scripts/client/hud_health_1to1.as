CHudHealthScript@ g_healthHud = null;

[ReplaceHud("Health")]
class CHudHealthScript {
    int m_iHealth = 100;
    int m_iFlags = 0;
    float m_fFade = 0.0f;
    float m_fAttackFront = 0.0f;
    float m_fAttackRear = 0.0f;
    float m_fAttackLeft = 0.0f;
    float m_fAttackRight = 0.0f;
    int m_HUD_dmg_bio = 0;
    int m_HUD_cross = 0;
    int m_bitsDamage = 0;

    CHudHealthScript() {
        @g_healthHud = this;
    }

    void Init() {
        m_iHealth = 100;
        m_iFlags = 0;
        m_fFade = 0.0f;
    }

    void VidInit() {
        m_HUD_dmg_bio = gHUD_GetSpriteIndex("dmg_bio") + 1;
        m_HUD_cross = gHUD_GetSpriteIndex("cross");
    }

    void Reset() {
        m_fFade = 0.0f;
        m_fAttackFront = 0.0f;
        m_fAttackRear = 0.0f;
        m_fAttackLeft = 0.0f;
        m_fAttackRight = 0.0f;
    }

    void MsgHealth(int x) {
        if (x != m_iHealth) {
            m_fFade = 100.0f;
            m_iHealth = x;
            m_iFlags |= HUD_ACTIVE;
        }
    }

    void MsgDamage(int armor, int damageTaken, int bits, const Vector &in fromVec) {
        m_bitsDamage |= bits;
        if (damageTaken > 0 || armor > 0) {
            m_fAttackFront = clamp(fromVec.x, 0.0f, 1.0f);
            m_fAttackRear = clamp(fromVec.y, 0.0f, 1.0f);
        }
    }

    void Draw(float flTime) {
        if ((m_iFlags & HUD_ACTIVE) == 0) {
            return;
        }
        int r = 255;
        int g = 160;
        int b = 0;
        if (m_iHealth <= 25) {
            r = 255;
            g = 16;
            b = 16;
        }
        if (m_fFade > 0.0f) {
            m_fFade -= 1.0f;
            if (m_fFade < 0.0f) {
                m_fFade = 0.0f;
            }
        }
        int crossSpr = gHUD_GetSprite(m_HUD_cross);
        wrect_t rc;
        if (crossSpr != 0 && gHUD_GetSpriteRect(m_HUD_cross, rc)) {
            SPR_Set(crossSpr, r, g, b);
            SPR_DrawAdditive(0, 16, Client::GetScreenHeight() - 48, rc);
        }
        gHUD_DrawHudNumber(48, Client::GetScreenHeight() - 48, DHN_DRAWZERO | DHN_3DIGITS, m_iHealth, r, g, b);
    }
}

[HookMessage("Health")]
int OnMsgHealth(const string &in name, int size) {
    int hp = READ_BYTE();
    if (READ_OK() == 0) {
        return 0;
    }
    if (@g_healthHud != null) {
        g_healthHud.MsgHealth(hp);
    }
    return 1;
}

[HookMessage("Damage")]
int OnMsgDamage(const string &in name, int size) {
    int armor = READ_BYTE();
    int damageTaken = READ_BYTE();
    int bits = READ_LONG();
    float x = READ_COORD();
    float y = READ_COORD();
    float z = READ_COORD();
    if (READ_OK() == 0) {
        return 0;
    }
    if (@g_healthHud != null) {
        g_healthHud.MsgDamage(armor, damageTaken, bits, Vector(x, y, z));
    }
    return 1;
}
