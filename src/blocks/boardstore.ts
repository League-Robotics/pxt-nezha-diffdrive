namespace diffDrive {
    // The robot's board, for a motor board that does not say which it is;
    // one that does always wins (platform/board.h). A `settings` system key, like the
    // radio address and the calibration.
    const boardKey = "#board"

    /** "nezha", "cutebot-pro", or "none" for a board number (board.h). */
    //% blockHidden=true
    export function boardName(kind: number): string {
        if (kind == 1) return "nezha"
        if (kind == 2) return "cutebot-pro"
        return "none"
    }

    /** The board number a run argument names, or 0: 1/"nezha", 2/"cutebot-pro". */
    //% blockHidden=true
    export function boardFromText(text: string): number {
        const t = text.toLowerCase()
        if (t == "1" || t == "nezha") return 1
        if (t == "2" || t == "cutebot-pro" || t == "cutebot") return 2
        return 0
    }

    /** The board kept in flash, or 0 if none is. */
    //% blockHidden=true
    export function storedBoard(): number {
        if (!settings.exists(boardKey)) return 0
        const kind = settings.readNumber(boardKey)
        return kind == 1 || kind == 2 ? kind : 0
    }

    //% blockHidden=true
    export function writeStoredBoard(kind: number): void {
        settings.writeNumber(boardKey, kind)
    }

    //% blockHidden=true
    export function removeStoredBoard(): void {
        settings.remove(boardKey)
    }

    /** Where this boot's board came from: "detected", "stored", "baked", or "none". */
    //% blockHidden=true
    export function boardSource(): string {
        if (boardKindDetected()) return "detected"
        if (storedBoard() != 0 && storedBoard() == boardKind()) return "stored"
        if (bakedBoardKind() != 0 && bakedBoardKind() == boardKind()) return "baked"
        return "none"
    }

    // Runs as the extension loads, before any user code can reach the
    // motors: the stored board wins over the build's baked one, and the
    // motor board's own answer over both.
    const bootStoredBoard = storedBoard()
    if (bootStoredBoard != 0) requestBoard(bootStoredBoard)
}
