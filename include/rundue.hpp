#pragma once

// `delr --run-due` -- one due recheck with no window, for a timer to call.
//
// One listing per call. The spacing between visits is then the timer's, and
// nothing has to be remembered from one call to the next.
//
// It grants itself nothing: it reads the same allowance the window saves and
// does nothing without a live one. It stands down while the window is open,
// because the window does this itself.
//
// Prints case ids and verdict names, never an address or a name, since a
// timer's output ends up in the system log.
namespace delr::rundue {

// 0: checked one, or there was nothing it may do. 1: could not run or save.
int run();

}  // namespace delr::rundue
