# AngelScript and ABI

- Respect the scope of the active stage. Include official AngelScript, asbind20, and addons at the exact revisions pinned in `docs/PLAN.md`, using official gitlinks and recursive checkout.
- Check registration return codes in Release builds as well as Debug. Make ownership of the engine, contexts, functions, and modules explicit, and document their release order.
- Before crediting a binding, test its calling conventions and boundary types on both Win32 and Linux x86. Record the version and the module loaded by each host.
