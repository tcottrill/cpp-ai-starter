#pragma once
// ft_log.h - the field test's log: one plain-text UTF-8 file, one write(2) per
// line (so a crash or a kill loses nothing), echoed to stderr. Every line
// starts with a monotonic timestamp (seconds since the program started).
//
// Lines written before the file is open (the backend name is part of the file
// name, and is only known after the window exists) are kept in memory and
// written, with their original timestamps, when Open() is called.
#include <mutex>
#include <string>
#include <vector>

class FtLog {
public:
	static FtLog& Get();

	// Starts the monotonic clock. Call first thing in main.
	void Start();
	double Now() const;

	// Chooses the directory (override, $HOME/WindowFieldTest, $XDG_STATE_HOME/
	// WindowFieldTest, /tmp), creates the file and flushes the buffered lines.
	// False when no file could be made (the log then only goes to stderr).
	bool Open(const std::string& dirOverride, const std::string& backend, const std::string& mode);

	void Line(const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
	void LineStr(const char* tag, const std::string& text);

	const std::string& Path() const { return m_path; }
	const std::string& Dir() const { return m_dir; }
	int Fd() const { return m_fd; }

	// The module's first log lines, kept for the environment step.
	void RememberModuleLine(const std::string& s);
	const std::vector<std::string>& ModuleLines() const { return m_moduleLines; }

	// For a crash handler: no allocation, no locks. Writes
	// "[ssss.mmm] [crash] <msg>\n" to the log file and stderr.
	static void CrashLine(const char* msg);

private:
	void Emit(const std::string& line);   // m_mutex held
	std::mutex m_mutex;
	std::vector<std::string> m_pending;
	std::vector<std::string> m_moduleLines;
	std::string m_path, m_dir;
	int m_fd = -1;
	long long m_startNs = 0;
};

// Wall-clock "YYYYMMDD-HHMMSS" in local time.
std::string FtWallStamp();
