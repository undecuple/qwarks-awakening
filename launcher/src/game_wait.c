/* Runs inside the Windows environment. The result file is for the parent launcher, separate from game output. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

int wmain(int argc, wchar_t **argv)
{
    if (argc != 5)
        return 1;

    STARTUPINFOW startup = {0};
    PROCESS_INFORMATION game;
    startup.cb = sizeof(startup);
    if (!CreateProcessW(argv[2], argv[4], NULL, NULL, TRUE, 0, NULL, argv[3], &startup, &game)) {
        fprintf(stderr, "Could not start the game program (Windows error %lu).\n", GetLastError());
        return 1;
    }
    CloseHandle(game.hThread);
    DWORD status;
    BOOL observed = WaitForSingleObject(game.hProcess, INFINITE) == WAIT_OBJECT_0 &&
                    GetExitCodeProcess(game.hProcess, &status);
    CloseHandle(game.hProcess);
    if (!observed) {
        fputs("Could not read the game program's exit code.\n", stderr);
        return 1;
    }

    HANDLE result = CreateFileW(argv[1], GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (result == INVALID_HANDLE_VALUE) {
        fputs("Could not open the game result file.\n", stderr);
        return 1;
    }
    char code[10];
    snprintf(code, sizeof(code), "%08lx\n", status);
    DWORD written;
    BOOL saved = WriteFile(result, code, 9, &written, NULL) && written == 9;
    CloseHandle(result);
    if (!saved)
        fputs("Could not write the game result.\n", stderr);
    return saved ? 0 : 1;
}
