// Aim Collider -- a hardware WRITE watchpoint on the enemy's aim-collider
// pointer field, overriding the pointer the game stores there with the
// enemy's own head-collider object.
//
// Ported from hook.h's collider lock. Conventions are taken verbatim from
// AimHookState::PdHwbpArmCollider and TwtHwbpArmCollider:
//   * write-type watchpoint on  enemy + AimCollider(),  all threads
//   * length 8 -- this field is a POINTER, unlike Aim Silent's Vector3 (12)
//   * x0 only is overridden: x0 is the value the game itself is writing,
//     and it is replaced with the head-collider pointer
//     (TwT spells the same thing TWT_REG_MODIFY_X(0) + regs[0])
//
// hook.h reads the two pieces like this, and that mapping is what this
// project's offsets correspond to:
//   HedColider    = Read<uintptr_t>(enemy + ColliderNode())  -> Offsets::HedColider    (0x740)
//   colliderField = enemy + AimCollider()                    -> Offsets::Colider_Field (0x80)
// Note HedColider is a POINTER read out of the enemy, not a bone transform.
// Both offsets are left out of the server-fed set on purpose, so they keep
// their verified static values and this feature does not depend on the
// panel sending them.
//
// No fallback. hook.h drops to a direct Write<uintptr_t>() when arming
// fails; that is exactly the out-of-band memory write the watchpoint exists
// to avoid, so it is not reproduced here -- a failed arm means the frame is
// skipped and the game's own pointer stands.

    bool collider_bp_supported() {
        return selected_driver_ == 3 || selected_driver_ == 4 ||
               selected_driver_ == 6 || selected_driver_ == 7;
    }
    const char* collider_bp_stage() const { return collider_bp_stage_; }
    int collider_bp_error() const { return collider_bp_error_; }
    bool collider_bp_armed() const { return collider_bp_addr_ != 0; }

    bool collider_bp_fail(const char* stage, int error) {
        collider_bp_stage_ = stage;
        collider_bp_error_ = error;
        return false;
    }

    // Arms (or re-points) the watchpoint and pushes the head-collider
    // pointer into it. Safe to call every poll: the install only re-runs
    // when the watched field address changes, which is hook.h's own
    // need_rearm condition (new enemy, or a new collider value).
    bool collider_bp_arm(uintptr_t field_address, uint64_t head_collider) {
        if (!field_address || !head_collider)
            return collider_bp_fail("Aim Collider arguments", EINVAL);
        if (!collider_bp_supported())
            return collider_bp_fail("Aim Collider driver support", ENOTSUP);
        if (pid <= 0) return collider_bp_fail("Aim Collider target process", ESRCH);

        std::lock_guard<std::mutex> lock(paradise_lock);

        if (selected_driver_ == 3) {
            // Appended to the shared Paradise point set, so Aim Collider,
            // Aim Silent and the aim engine's execute points coexist.
            if (collider_bp_addr_ != field_address) {
                collider_bp_want_addr_ = field_address;
                if (!paradise_rebuild_points_locked())
                    return collider_bp_fail("Aim Collider Paradise watchpoint installation", errno);
                collider_bp_addr_ = field_address;
            }
            paradise_bp_record record{};
            record.x0 = head_collider;
            if (!paradise->hwbp_set_record(collider_paradise_index_, 0, &record))
                return collider_bp_fail("Aim Collider Paradise register override", errno);
            collider_bp_value_ = head_collider;
            collider_bp_stage_ = "Aim Collider armed (Paradise write watchpoint)";
            collider_bp_error_ = 0;
            return true;
        }

        if (selected_driver_ == 4) {
            if (twt_fd < 0) return collider_bp_fail("Aim Collider TWT device", ENODEV);
            if (collider_bp_addr_ != field_address) {
                collider_bp_release_locked();
                if (ioctl(twt_fd, twt_bp::check, 0) != 0 && ioctl(twt_fd, twt_bp::init, 0) != 0)
                    return collider_bp_fail("Aim Collider TWT initialization", errno);
                auto tids = native_thread_ids();   // sorted ascending
                if (tids.empty())
                    return collider_bp_fail("Aim Collider TWT thread enumeration", ESRCH);
                if (tids.size() > kSilentThreadCap) tids.resize(kSilentThreadCap);
                for (pid_t tid : tids) {
                    twt_bp::Install request{};
                    request.pid     = tid;
                    request.address = field_address;
                    request.length  = 8;          // pointer
                    request.type    = 2;          // write
                    request.flags   = 1;
                    errno = 0;
                    if (ioctl(twt_fd, twt_bp::install, &request) != 0) continue;
                    if (!request.address) continue;   // handle returns in place
                    collider_twt_handles_.push_back(request.address);
                }
                if (collider_twt_handles_.empty())
                    return collider_bp_fail("Aim Collider TWT watchpoint installation",
                                            errno ? errno : ENOSPC);
                collider_bp_addr_ = field_address;
            }
            alignas(16) twt_bp::Registers registers{};
            registers.x[0] = head_collider;
            bool any = false;
            for (uint64_t handle : collider_twt_handles_) {
                twt_bp::Modify request{handle, (1ULL << 0), 0,
                                       reinterpret_cast<uint64_t>(&registers)};
                errno = 0;
                if (ioctl(twt_fd, twt_bp::modify, &request) == 0) any = true;
            }
            if (!any) return collider_bp_fail("Aim Collider TWT register override", errno);
            collider_bp_value_ = head_collider;
            collider_bp_stage_ = "Aim Collider armed (TWT write watchpoint)";
            collider_bp_error_ = 0;
            return true;
        }

        if (selected_driver_ == 6) {
            if (!nb9_connected || !nb9_driver)
                return collider_bp_fail("Aim Collider NB9 driver", ENODEV);
            nb9::HW_BP_INFO info{};
            info.pid  = pid;
            info.addr = field_address;
            info.type = 2;   // write
            info.len  = 8;   // pointer
            info.is_write_gp_regs = true;
            info.gp_reg_count     = 1;
            info.gp_reg_indices[0] = 0;
            info.gp_reg_values[0]  = head_collider;
            const bool fresh_point = (collider_bp_addr_ != field_address);
            if (fresh_point) collider_bp_release_locked();
            errno = 0;
            const bool ok = fresh_point ? nb9_driver->AddHwBp(&info)
                                        : nb9_driver->UpdateAndEnableHwBp(&info);
            if (!ok) return collider_bp_fail(fresh_point
                        ? "Aim Collider NB9 watchpoint installation"
                        : "Aim Collider NB9 register override", errno);
            collider_bp_addr_ = field_address;
            collider_bp_value_ = head_collider;
            collider_bp_stage_ = "Aim Collider armed (NB9 write watchpoint)";
            collider_bp_error_ = 0;
            return true;
        }

        // DitPro: per-TID, same shape as its other points.
        if (!ditpro_connected || !ditpro_driver)
            return collider_bp_fail("Aim Collider DitPro driver", ENODEV);
        if (collider_bp_addr_ != field_address) {
            collider_bp_release_locked();
            auto tids = ditpro::Driver::all_tids(pid);
            if (tids.empty())
                return collider_bp_fail("Aim Collider DitPro thread enumeration", ESRCH);
            std::sort(tids.begin(), tids.end());
            if (tids.size() > kSilentThreadCap) tids.resize(kSilentThreadCap);
            errno = 0;
            for (int tid : tids)
                if (ditpro_driver->bp_install_typed(tid, field_address, ditpro::kTypeWrite, 8))
                    collider_ditpro_tids_.push_back(tid);
            if (collider_ditpro_tids_.empty())
                return collider_bp_fail("Aim Collider DitPro watchpoint installation", errno);
            collider_bp_addr_ = field_address;
        }
        const uint64_t value = head_collider;
        bool any = false;
        for (int tid : collider_ditpro_tids_)
            if (ditpro_driver->bp_override_gp(tid, field_address, (1u << 0), &value, 1)) any = true;
        if (!any) return collider_bp_fail("Aim Collider DitPro register override", errno);
        collider_bp_value_ = head_collider;
        collider_bp_stage_ = "Aim Collider armed (DitPro write watchpoint)";
        collider_bp_error_ = 0;
        return true;
    }

    // Withdraws the override and removes the watchpoint, leaving no edit
    // behind on any thread.
    bool collider_bp_release_locked() {
        bool ok = true;
        if (selected_driver_ == 3) {
            if (collider_bp_addr_) {
                collider_bp_want_addr_ = 0;
                // Rebuild without our point so the aim engine's points and
                // Aim Silent's watchpoint stay armed.
                ok = paradise_rebuild_points_locked();
            }
        } else if (selected_driver_ == 4) {
            if (twt_fd >= 0) {
                for (uint64_t handle : collider_twt_handles_) {
                    alignas(16) twt_bp::Registers registers{};
                    twt_bp::Modify clear{handle, 0, 0, reinterpret_cast<uint64_t>(&registers)};
                    ioctl(twt_fd, twt_bp::modify, &clear);
                    uint64_t victim = handle;
                    errno = 0;
                    if (ioctl(twt_fd, twt_bp::remove, &victim) != 0 && errno != ENOENT) ok = false;
                }
            }
            collider_twt_handles_.clear();
        } else if (selected_driver_ == 6) {
            if (collider_bp_addr_ && nb9_connected && nb9_driver)
                ok = nb9_driver->DisableHwBp(pid, collider_bp_addr_);
        } else if (selected_driver_ == 7) {
            if (ditpro_connected && ditpro_driver && collider_bp_addr_) {
                for (int tid : collider_ditpro_tids_) {
                    ditpro_driver->bp_override_gp(tid, collider_bp_addr_, 0, nullptr, 0);
                    if (!ditpro_driver->bp_remove(tid, collider_bp_addr_)) ok = false;
                }
            }
            collider_ditpro_tids_.clear();
        }
        collider_bp_addr_ = 0;
        collider_bp_value_ = 0;
        return ok;
    }

    bool collider_bp_disarm() {
        std::lock_guard<std::mutex> lock(paradise_lock);
        if (!collider_bp_addr_ && collider_twt_handles_.empty() &&
            collider_ditpro_tids_.empty()) {
            collider_bp_stage_ = "Aim Collider off";
            return true;
        }
        const bool ok = collider_bp_release_locked();
        collider_bp_stage_ = ok ? "Aim Collider off" : "Aim Collider disarm incomplete";
        return ok;
    }
