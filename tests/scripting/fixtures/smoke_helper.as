string smoke_helper_format(const array<string>@ items) {
    string result = "";
    for (uint i = 0; i < items.length(); ++i) {
        if (i > 0) {
            result += "|";
        }
        result += items[i];
    }
    return result;
}
