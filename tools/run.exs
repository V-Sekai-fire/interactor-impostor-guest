defmodule Run do
  @moduledoc false

  def cmd(exe, args, opts \\ []) do
    env = for {k, v} <- Keyword.get(opts, :env, []), do: {String.to_charlist(k), String.to_charlist(v)}

    # A Godot -s script with a script error never quits, so a run past the deadline is killed with -9.
    port =
      Port.open({:spawn_executable, "/usr/bin/env"}, [
        :binary,
        :exit_status,
        :stderr_to_stdout,
        :hide,
        args: [exe | args],
        cd: Keyword.get(opts, :cd, File.cwd!()),
        env: env
      ])

    # A command that has already exited has no port info left; its output and status are in the mailbox.
    pid = with {:os_pid, pid} <- Port.info(port, :os_pid), do: pid
    deadline = System.monotonic_time(:millisecond) + Keyword.get(opts, :deadline_ms, 600_000)
    collect(port, pid, deadline, [])
  end

  defp collect(port, pid, deadline, acc) do
    wait = max(deadline - System.monotonic_time(:millisecond), 0)

    receive do
      {^port, {:data, data}} -> collect(port, pid, deadline, [acc | data])
      {^port, {:exit_status, code}} -> {code, IO.iodata_to_binary(acc)}
    after
      wait ->
        if pid, do: System.cmd("kill", ["-9", Integer.to_string(pid)])
        {:timeout, IO.iodata_to_binary(acc)}
    end
  end

  def tail(text, n \\ 14) do
    text |> String.split("\n", trim: true) |> Enum.take(-n) |> Enum.join("\n")
  end

  def pin(repo, name) do
    [_, commit] = Regex.run(~r|github.com/#{name}"?\n\s+commit: "?([0-9a-f]{40})|, File.read!(Path.join(repo, "CITATION.cff")))
    commit
  end

  def fail(message) do
    IO.puts("RESULT: FAIL #{message}")
    System.halt(1)
  end
end
