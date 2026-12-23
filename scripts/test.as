#include "smoke_helper.as"

class SmokePayload {
    int baseValue;

    SmokePayload() {
        baseValue = 42;
    }

    int compute(int delta) const {
        return baseValue + delta;
    }
}

string run_smoke(array<string>@ items) {
    items.insertLast("angelscript");
    string joined = smoke_helper_format(items);
    smoke_log("smoke:" + joined);
    return joined;
}
