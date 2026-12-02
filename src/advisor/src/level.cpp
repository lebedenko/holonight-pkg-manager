#include "holonight_packages_advisor/level.h"

namespace holonight_packages_advisor {

std::string_view levelName(Level level) noexcept {
  switch (level) {
    case Level::None:
      return "None";
    case Level::RestartApplication:
      return "Restart application";
    case Level::RestartServices:
      return "Restart affected services";
    case Level::LogOut:
      return "Log out and back in";
    case Level::RebootRecommended:
      return "Reboot recommended";
    case Level::RebootStronglyRecommended:
      return "Reboot strongly recommended";
    case Level::ManualIntervention:
      return "Manual intervention required";
  }
  return "None";
}

}  // namespace holonight_packages_advisor
