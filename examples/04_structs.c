// =============================================================================
// 04_structs.c -- Struct Definitions & Member Manipulation
// =============================================================================

struct Point {
    int x;
    int y;
    int score;
};

int main() {
    struct Point player;
    player.x = 25;
    player.y = 75;
    player.score = 500;

    print("Player Initialized:\n");
    print("  X: "); println(player.x);
    print("  Y: "); println(player.y);
    print("  Score: "); println(player.score);

    int sum = player.x + player.y;
    print("Total Position: ");
    println(sum);

    return player.score;
}
